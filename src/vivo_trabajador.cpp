#include "buffer.hpp"
#include "ipc.hpp"
#include "modulos.hpp"
#include "tipos.hpp"
#include "vivo.hpp"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <mutex>
#include <string>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>
#include <vector>

namespace logpulse {

namespace {

volatile sig_atomic_t g_detener_trabajador = 0;

void manejar_senal_trabajador(int /*sig*/) {
    g_detener_trabajador = 1;
}

struct EstadoHilo {
    std::mutex mtx;
    AcumuladorMetricas acc;
    double suma_latencia_ms = 0.0;
    double max_latencia_ms = 0.0;
    std::uint64_t conteo_latencia = 0;
    std::uint64_t errores_5xx_ventana = 0;
    std::uint64_t latencias_altas_ventana = 0;
};

struct ArchivoSeguimiento {
    std::string ruta;
    int fd = -1;
    ino_t inode = 0;
    off_t offset = 0;
    std::string resto;
    bool aviso_ausente = false;
    bool aviso_no_regular = false;
};

void copiar_texto(char* dst, std::size_t cap, const std::string& src) {
    if (cap == 0) return;
    const std::size_t len = std::min(src.size(), cap - 1);
    std::memcpy(dst, src.data(), len);
    dst[len] = '\0';
}

void hilo_parseador_vivo(BufferAcotado& buffer, EstadoHilo& estado) {
    for (;;) {
        ItemBuffer item = buffer.consumir();
        if (item.es_pildora) {
            break;
        }
        RegistroLog reg;
        const bool ok = parsear_linea(item.linea, reg);

        std::lock_guard<std::mutex> lock(estado.mtx);
        if (ok) {
            estado.acc.registrar_valido(reg);
            estado.suma_latencia_ms += reg.latencia_ms;
            ++estado.conteo_latencia;
            if (reg.latencia_ms > estado.max_latencia_ms) {
                estado.max_latencia_ms = reg.latencia_ms;
            }
            if (reg.codigo_estado >= 500 && reg.codigo_estado < 600) {
                ++estado.errores_5xx_ventana;
            }
            if (reg.latencia_ms >= 1000.0) {
                ++estado.latencias_altas_ventana;
            }
        } else {
            estado.acc.registrar_malformado();
        }
    }
}

void emitir_lineas_desde_buffer(const char* datos,
                                std::size_t len,
                                std::string& resto,
                                BufferAcotado& buffer) {
    std::size_t inicio = 0;
    for (std::size_t i = 0; i < len; ++i) {
        if (datos[i] == '\n') {
            std::string linea;
            if (!resto.empty()) {
                linea.swap(resto);
            }
            linea.append(datos + inicio, i - inicio);
            if (!linea.empty() && linea.back() == '\r') {
                linea.pop_back();
            }
            buffer.producir(ItemBuffer{std::move(linea), false});
            inicio = i + 1;
        }
    }
    if (inicio < len) {
        resto.append(datos + inicio, len - inicio);
    }
}

bool leer_pendiente_fd(ArchivoSeguimiento& seg,
                       BufferAcotado& buffer,
                       std::size_t max_bytes_ciclo) {
    if (seg.fd < 0) return false;
    char buf[65536];
    std::size_t leido_ciclo = 0;
    bool hubo_datos = false;

    while (leido_ciclo < max_bytes_ciclo && g_detener_trabajador == 0) {
        const ssize_t n = read(seg.fd, buf, sizeof(buf));
        if (n > 0) {
            hubo_datos = true;
            seg.offset += n;
            leido_ciclo += static_cast<std::size_t>(n);
            emitir_lineas_desde_buffer(buf, static_cast<std::size_t>(n),
                                       seg.resto, buffer);
        } else if (n == 0) {
            break;
        } else {
            if (errno == EINTR) continue;
            break;
        }
    }
    return hubo_datos;
}

bool verificar_y_leer_archivo(ArchivoSeguimiento& seg,
                              BufferAcotado& buffer,
                              int fd_evt,
                              std::uint64_t& rotaciones,
                              bool pausado) {
    struct stat st {};
    if (stat(seg.ruta.c_str(), &st) != 0) {
        if (seg.fd >= 0) {
            close(seg.fd);
            seg.fd = -1;
            seg.inode = 0;
            seg.offset = 0;
            seg.resto.clear();
        }
        if (!seg.aviso_ausente) {
            enviar_evento_pipe(fd_evt, "[AVISO] Esperando archivo: " + seg.ruta);
            seg.aviso_ausente = true;
        }
        return false;
    }

    seg.aviso_ausente = false;
    if (!S_ISREG(st.st_mode)) {
        if (!seg.aviso_no_regular) {
            enviar_evento_pipe(fd_evt, "[ERROR] No es archivo regular: " + seg.ruta);
            seg.aviso_no_regular = true;
        }
        return false;
    }
    seg.aviso_no_regular = false;

    if (seg.fd < 0) {
        const int nuevo_fd = open(seg.ruta.c_str(), O_RDONLY);
        if (nuevo_fd < 0) {
            return false;
        }
        seg.fd = nuevo_fd;
        seg.inode = st.st_ino;
        seg.offset = 0;
        seg.resto.clear();
        enviar_evento_pipe(fd_evt, "[INFO] Monitoreando: " + seg.ruta);
    } else if (st.st_ino != seg.inode) {
        // Archivo rotado: drenar resto del descriptor anterior y abrir el nuevo.
        (void)leer_pendiente_fd(seg, buffer, 1024 * 1024);
        if (!seg.resto.empty()) {
            if (seg.resto.back() == '\r') seg.resto.pop_back();
            buffer.producir(ItemBuffer{std::move(seg.resto), false});
            seg.resto.clear();
        }
        close(seg.fd);
        seg.fd = open(seg.ruta.c_str(), O_RDONLY);
        if (seg.fd < 0) {
            seg.inode = 0;
            seg.offset = 0;
            return false;
        }
        struct stat st_nuevo {};
        if (fstat(seg.fd, &st_nuevo) == 0) {
            seg.inode = st_nuevo.st_ino;
        } else {
            seg.inode = st.st_ino;
        }
        seg.offset = 0;
        ++rotaciones;
        enviar_evento_pipe(fd_evt, "[ROTACION] Nuevo archivo detectado: " + seg.ruta);
    } else if (st.st_size < seg.offset) {
        // Truncado in-place (copytruncate).
        lseek(seg.fd, 0, SEEK_SET);
        seg.offset = 0;
        seg.resto.clear();
        ++rotaciones;
        enviar_evento_pipe(fd_evt, "[ROTACION] Truncamiento detectado: " + seg.ruta);
    }

    if (pausado) {
        return false;
    }

    return leer_pendiente_fd(seg, buffer, 2 * 1024 * 1024);
}

void publicar_snapshot(EstadoCompartido* shm,
                       std::vector<EstadoHilo>& estados,
                       const std::string& archivo_actual,
                       std::uint64_t rotaciones,
                       bool pausado,
                       bool activo,
                       bool terminado,
                       double tiempo_activo_s,
                       double dt_ventana_s,
                       std::uint64_t& lineas_previas,
                       int fd_evt) {
    AcumuladorMetricas total;
    double suma_lat = 0.0;
    double max_lat = 0.0;
    std::uint64_t conteo_lat = 0;
    std::uint64_t err_5xx_rec = 0;
    std::uint64_t lat_alta_rec = 0;

    for (auto& est : estados) {
        std::lock_guard<std::mutex> lock(est.mtx);
        total.fusionar(est.acc);
        suma_lat += est.suma_latencia_ms;
        if (est.max_latencia_ms > max_lat) {
            max_lat = est.max_latencia_ms;
        }
        conteo_lat += est.conteo_latencia;
        err_5xx_rec += est.errores_5xx_ventana;
        lat_alta_rec += est.latencias_altas_ventana;
        est.errores_5xx_ventana = 0;
        est.latencias_altas_ventana = 0;
    }

    if (err_5xx_rec >= 50) {
        enviar_evento_pipe(fd_evt, "[ALERTA] Rafaga de errores 5xx (" +
                                       std::to_string(err_5xx_rec) + " en ciclo)");
    }
    if (lat_alta_rec >= 25) {
        enviar_evento_pipe(fd_evt, "[ALERTA] Picos de latencia >= 1s (" +
                                       std::to_string(lat_alta_rec) + " peticiones)");
    }

    const ResumenMetricas res = total.generar_resumen(MAX_TOP_SHM);
    double tasa_lineas_seg = 0.0;
    if (dt_ventana_s > 0.0 && res.total_lineas >= lineas_previas) {
        tasa_lineas_seg =
            static_cast<double>(res.total_lineas - lineas_previas) / dt_ventana_s;
    }
    lineas_previas = res.total_lineas;

    bloquear_shm(shm);
    ++shm->secuencia;
    shm->total_lineas = res.total_lineas;
    shm->lineas_validas = res.lineas_validas;
    shm->lineas_malformadas = res.lineas_malformadas;
    shm->total_bytes = res.total_bytes;
    shm->errores_4xx = res.errores_4xx;
    shm->errores_5xx = res.errores_5xx;
    shm->latencia_promedio_ms =
        (conteo_lat > 0) ? (suma_lat / static_cast<double>(conteo_lat)) : 0.0;
    shm->latencia_max_ms = max_lat;
    shm->tasa_lineas_seg = tasa_lineas_seg;
    shm->tiempo_activo_s = tiempo_activo_s;
    shm->rotaciones_detectadas = rotaciones;
    shm->trabajador_activo = activo;
    shm->pausado = pausado;
    shm->terminado = terminado;
    copiar_texto(shm->archivo_actual, sizeof(shm->archivo_actual), archivo_actual);

    shm->num_codigos = 0;
    for (const auto& [codigo, cant] : res.conteo_por_codigo) {
        if (shm->num_codigos >= MAX_CODIGOS_SHM) break;
        shm->codigos[shm->num_codigos++] = CodigoConteoShm{codigo, cant};
    }

    shm->num_top_ips = 0;
    for (const auto& e : res.top_ips) {
        if (shm->num_top_ips >= MAX_TOP_SHM) break;
        auto& dst = shm->top_ips[shm->num_top_ips++];
        copiar_texto(dst.clave, sizeof(dst.clave), e.clave);
        dst.conteo = e.conteo;
    }

    shm->num_top_rutas = 0;
    for (const auto& e : res.top_rutas) {
        if (shm->num_top_rutas >= MAX_TOP_SHM) break;
        auto& dst = shm->top_rutas[shm->num_top_rutas++];
        copiar_texto(dst.clave, sizeof(dst.clave), e.clave);
        dst.conteo = e.conteo;
    }
    desbloquear_shm(shm);
}

void reiniciar_metricas_locales(std::vector<EstadoHilo>& estados,
                                std::uint64_t& rotaciones) {
    for (auto& est : estados) {
        std::lock_guard<std::mutex> lock(est.mtx);
        est.acc = AcumuladorMetricas{};
        est.suma_latencia_ms = 0.0;
        est.max_latencia_ms = 0.0;
        est.conteo_latencia = 0;
        est.errores_5xx_ventana = 0;
        est.latencias_altas_ventana = 0;
    }
    rotaciones = 0;
}

}  // namespace

int ejecutar_trabajador_vivo(const std::vector<std::string>& archivos,
                             int num_hilos,
                             int fd_cmd_lectura,
                             int fd_evt_escritura,
                             EstadoCompartido* shm) {
    struct sigaction sa_term {};
    sa_term.sa_handler = manejar_senal_trabajador;
    sigemptyset(&sa_term.sa_mask);
    sigaction(SIGINT, &sa_term, nullptr);
    sigaction(SIGTERM, &sa_term, nullptr);

    struct sigaction sa_def {};
    sa_def.sa_handler = SIG_DFL;
    sigemptyset(&sa_def.sa_mask);
    sigaction(SIGCHLD, &sa_def, nullptr);

    struct sigaction sa_ign {};
    sa_ign.sa_handler = SIG_IGN;
    sigemptyset(&sa_ign.sa_mask);
    sigaction(SIGPIPE, &sa_ign, nullptr);

    configurar_no_bloqueante(fd_cmd_lectura);
    configurar_no_bloqueante(fd_evt_escritura);

    BufferAcotado buffer(CAPACIDAD_BUFFER);
    std::vector<EstadoHilo> estados(static_cast<std::size_t>(num_hilos));
    std::vector<std::thread> parseadores;
    parseadores.reserve(static_cast<std::size_t>(num_hilos));

    for (int i = 0; i < num_hilos; ++i) {
        parseadores.emplace_back(hilo_parseador_vivo, std::ref(buffer),
                                 std::ref(estados[static_cast<std::size_t>(i)]));
    }

    std::vector<ArchivoSeguimiento> seguimientos;
    seguimientos.reserve(archivos.size());
    for (const auto& ruta : archivos) {
        ArchivoSeguimiento seg;
        seg.ruta = ruta;
        seguimientos.push_back(std::move(seg));
    }

    const std::string etiqueta_archivos =
        archivos.size() == 1 ? archivos[0]
                             : (archivos[0] + " (+" + std::to_string(archivos.size() - 1) + ")");

    bool pausado = false;
    bool salir = false;
    std::uint64_t rotaciones = 0;

    const auto inicio = std::chrono::steady_clock::now();
    auto ultimo_pub = inicio;
    std::uint64_t lineas_previas = 0;

    enviar_evento_pipe(fd_evt_escritura,
                       "[INFO] Trabajador vivo iniciado (PID " +
                           std::to_string(getpid()) + ", " +
                           std::to_string(num_hilos) + " hilos)");

    while (!salir && g_detener_trabajador == 0) {
        // Procesar comandos del padre por pipe.
        char cmd = 0;
        ssize_t n_cmd = 0;
        while ((n_cmd = read(fd_cmd_lectura, &cmd, 1)) > 0) {
            if (cmd == CMD_PAUSAR) {
                pausado = !pausado;
                enviar_evento_pipe(fd_evt_escritura,
                                   pausado ? "[INFO] Lectura pausada"
                                           : "[INFO] Lectura reanudada");
            } else if (cmd == CMD_REINICIAR) {
                reiniciar_metricas_locales(estados, rotaciones);
                lineas_previas = 0;
                enviar_evento_pipe(fd_evt_escritura, "[INFO] Metricas reiniciadas");
            } else if (cmd == CMD_SALIR) {
                salir = true;
                break;
            }
        }
        if (n_cmd == 0) {
            // El padre cerro el pipe de comandos.
            salir = true;
        }
        if (salir || g_detener_trabajador != 0) {
            break;
        }

        bool hubo_datos = false;
        for (auto& seg : seguimientos) {
            if (verificar_y_leer_archivo(seg, buffer, fd_evt_escritura,
                                         rotaciones, pausado)) {
                hubo_datos = true;
            }
        }

        const auto ahora = std::chrono::steady_clock::now();
        const std::chrono::duration<double> dt_pub = ahora - ultimo_pub;
        if (dt_pub.count() >= 0.2) {
            const std::chrono::duration<double> dt_total = ahora - inicio;
            ultimo_pub = ahora;

            publicar_snapshot(shm, estados, etiqueta_archivos, rotaciones,
                              pausado, true, false, dt_total.count(),
                              dt_pub.count(), lineas_previas, fd_evt_escritura);
        }

        if (!hubo_datos) {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
    }

    for (auto& seg : seguimientos) {
        if (seg.fd >= 0) {
            close(seg.fd);
            seg.fd = -1;
        }
    }

    for (int i = 0; i < num_hilos; ++i) {
        buffer.producir(ItemBuffer{"", true});
    }
    for (auto& t : parseadores) {
        t.join();
    }

    const std::chrono::duration<double> dt_final =
        std::chrono::steady_clock::now() - inicio;
    publicar_snapshot(shm, estados, etiqueta_archivos, rotaciones,
                      pausado, false, true, dt_final.count(),
                      0.0, lineas_previas, fd_evt_escritura);
    enviar_evento_pipe(fd_evt_escritura, "[FIN] Trabajador finalizado");

    close(fd_cmd_lectura);
    close(fd_evt_escritura);
    return 0;
}

}  // namespace logpulse
