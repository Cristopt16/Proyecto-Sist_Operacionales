#include "ipc.hpp"
#include "vivo.hpp"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <deque>
#include <iomanip>
#include <iostream>
#include <ncurses.h>
#include <sstream>
#include <string>
#include <thread>
#include <unistd.h>
#include <vector>

namespace logpulse {

namespace {

constexpr std::size_t MAX_EVENTOS_UI = 10;

std::string formatear_bytes(std::uint64_t bytes) {
    static constexpr const char* kUnidades[] = {"B", "KiB", "MiB", "GiB", "TiB"};
    double val = static_cast<double>(bytes);
    std::size_t idx = 0;
    while (val >= 1024.0 && idx < 4) {
        val /= 1024.0;
        ++idx;
    }
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(idx == 0 ? 0 : 2) << val << " "
        << kUnidades[idx];
    return oss.str();
}

void leer_eventos_pipe(int fd_evt,
                       std::string& buffer_parcial,
                       std::deque<std::string>& eventos) {
    char buf[2048];
    for (;;) {
        const ssize_t n = read(fd_evt, buf, sizeof(buf));
        if (n > 0) {
            buffer_parcial.append(buf, static_cast<std::size_t>(n));
            std::size_t pos = 0;
            while ((pos = buffer_parcial.find('\n')) != std::string::npos) {
                std::string linea = buffer_parcial.substr(0, pos);
                buffer_parcial.erase(0, pos + 1);
                if (!linea.empty()) {
                    eventos.push_back(std::move(linea));
                    if (eventos.size() > MAX_EVENTOS_UI) {
                        eventos.pop_front();
                    }
                }
            }
        } else if (n < 0 && errno == EINTR) {
            continue;
        } else {
            break;  // EAGAIN o EOF
        }
    }
}

void copiar_snapshot_shm(EstadoCompartido* shm, EstadoCompartido& copia) {
    bloquear_shm(shm);
    std::memcpy(&copia, shm, sizeof(EstadoCompartido));
    desbloquear_shm(shm);
}

void enviar_comando_hijo(int fd_cmd, char cmd) {
    if (fd_cmd < 0) return;
    while (write(fd_cmd, &cmd, 1) < 0 && errno == EINTR) {
    }
}

void dibujar_barra_texto(int y, int x, int ancho, double fraccion) {
    if (ancho <= 2) return;
    const int relleno = static_cast<int>(
        std::clamp(fraccion, 0.0, 1.0) * static_cast<double>(ancho));
    mvaddch(y, x, '[');
    for (int i = 0; i < ancho; ++i) {
        addch(i < relleno ? '#' : '.');
    }
    addch(']');
}

std::string recortar_texto(const char* txt, std::size_t max_len) {
    std::string s(txt);
    if (s.size() > max_len && max_len >= 4) {
        s.resize(max_len - 3);
        s += "...";
    } else if (s.size() > max_len) {
        s.resize(max_len);
    }
    return s;
}

void dibujar_ui_ncurses(const EstadoCompartido& est,
                        const std::deque<std::string>& eventos,
                        pid_t pid_hijo,
                        int num_hilos,
                        bool hijo_caido,
                        int codigo_hijo) {
    erase();
    int max_y = 0;
    int max_x = 0;
    getmaxyx(stdscr, max_y, max_x);

    if (max_y < 14 || max_x < 55) {
        mvprintw(0, 0, "Terminal muy pequena (%dx%d). Minimo 55x14.", max_x, max_y);
        mvprintw(1, 0, "Lineas: %llu | 4xx: %llu | 5xx: %llu | [Q] Salir",
                 static_cast<unsigned long long>(est.total_lineas),
                 static_cast<unsigned long long>(est.errores_4xx),
                 static_cast<unsigned long long>(est.errores_5xx));
        refresh();
        return;
    }

    // 1. Barra de titulo
    attron(COLOR_PAIR(1) | A_BOLD);
    mvhline(0, 0, ' ', max_x);
    mvprintw(0, 1, "LogPulse - Monitor en Vivo | Padre PID %d | Hijo PID %d | %d hilos",
             static_cast<int>(getpid()), static_cast<int>(pid_hijo), num_hilos);
    attroff(COLOR_PAIR(1) | A_BOLD);

    // 2. Estado y archivo
    const char* texto_estado = "INICIANDO";
    int color_estado = 3;
    if (hijo_caido) {
        texto_estado = "HIJO FINALIZADO";
        color_estado = (codigo_hijo == 0) ? 2 : 4;
    } else if (est.pausado) {
        texto_estado = "PAUSADO";
        color_estado = 3;
    } else if (est.trabajador_activo) {
        texto_estado = "ACTIVO";
        color_estado = 2;
    }

    mvprintw(2, 1, "Archivo: %-*s", std::max(10, max_x - 35),
             recortar_texto(est.archivo_actual[0] ? est.archivo_actual : "(esperando)",
                            static_cast<std::size_t>(std::max(10, max_x - 36))).c_str());
    mvprintw(2, max_x - 24, "Estado: ");
    attron(COLOR_PAIR(color_estado) | A_BOLD);
    printw("%s", texto_estado);
    attroff(COLOR_PAIR(color_estado) | A_BOLD);

    // 3. Metricas principales
    mvhline(3, 1, ACS_HLINE, max_x - 2);
    mvprintw(4, 1, "Lineas totales: %-12llu  Validas: %-12llu  Malformadas: %-8llu",
             static_cast<unsigned long long>(est.total_lineas),
             static_cast<unsigned long long>(est.lineas_validas),
             static_cast<unsigned long long>(est.lineas_malformadas));

    mvprintw(5, 1, "Tasa: %8.1f lin/s        Tiempo: %7.1f s      Trafico: %s",
             est.tasa_lineas_seg, est.tiempo_activo_s,
             formatear_bytes(est.total_bytes).c_str());

    mvprintw(6, 1, "Errores 4xx: ");
    attron(COLOR_PAIR(3) | A_BOLD);
    printw("%-10llu", static_cast<unsigned long long>(est.errores_4xx));
    attroff(COLOR_PAIR(3) | A_BOLD);
    printw("  Errores 5xx: ");
    attron(COLOR_PAIR(4) | A_BOLD);
    printw("%-10llu", static_cast<unsigned long long>(est.errores_5xx));
    attroff(COLOR_PAIR(4) | A_BOLD);
    printw("  Latencia prom/max: %.1f / %.1f ms  Rot: %llu",
           est.latencia_promedio_ms, est.latencia_max_ms,
           static_cast<unsigned long long>(est.rotaciones_detectadas));

    // 4. Codigos HTTP
    mvhline(7, 1, ACS_HLINE, max_x - 2);
    attron(A_BOLD);
    mvprintw(8, 1, "Codigos HTTP:");
    attroff(A_BOLD);

    int fila = 9;
    for (std::size_t i = 0; i < est.num_codigos && i < 8; ++i) {
        const auto& c = est.codigos[i];
        const double frac = (est.lineas_validas > 0)
                                ? static_cast<double>(c.conteo) /
                                      static_cast<double>(est.lineas_validas)
                                : 0.0;
        const int col = (i % 2 == 0) ? 1 : (max_x / 2 + 1);
        const int y_pos = fila + static_cast<int>(i / 2);
        if (y_pos >= max_y - 6) break;
        mvprintw(y_pos, col, "%3d: %-9llu (%5.1f%%) ",
                 c.codigo, static_cast<unsigned long long>(c.conteo), frac * 100.0);
        dibujar_barra_texto(y_pos, col + 24, std::min(12, max_x / 2 - 28), frac);
    }
    fila += std::max(1, (std::min<int>(8, static_cast<int>(est.num_codigos)) + 1) / 2);

    // 5. Top IPs y Top Rutas
    if (fila + 5 < max_y - 3) {
        mvhline(fila, 1, ACS_HLINE, max_x - 2);
        ++fila;
        const int mitad = max_x / 2;
        attron(A_BOLD);
        mvprintw(fila, 1, "Top IPs:");
        mvprintw(fila, mitad + 1, "Top Rutas:");
        attroff(A_BOLD);
        ++fila;

        const int espacio_ranking = std::max(0, max_y - 6 - fila);
        const int max_items = std::min<int>(static_cast<int>(MAX_TOP_SHM), espacio_ranking);
        const int ancho_col = std::max(10, mitad - 14);
        for (int i = 0; i < max_items; ++i) {
            if (static_cast<std::size_t>(i) < est.num_top_ips) {
                const auto& e = est.top_ips[i];
                mvprintw(fila + i, 1, "%d. %-*s (%llu)", i + 1, ancho_col,
                         recortar_texto(e.clave, static_cast<std::size_t>(ancho_col)).c_str(),
                         static_cast<unsigned long long>(e.conteo));
            }
            if (static_cast<std::size_t>(i) < est.num_top_rutas) {
                const auto& e = est.top_rutas[i];
                mvprintw(fila + i, mitad + 1, "%d. %-*s (%llu)", i + 1, ancho_col,
                         recortar_texto(e.clave, static_cast<std::size_t>(ancho_col)).c_str(),
                         static_cast<unsigned long long>(e.conteo));
            }
        }
        fila += max_items;
    }

    // 6. Eventos recientes desde pipe
    const int inicio_evt = std::max(fila, max_y - 5);
    if (inicio_evt < max_y - 1) {
        mvhline(inicio_evt, 1, ACS_HLINE, max_x - 2);
        int y_evt = inicio_evt + 1;
        const int lineas_evt = max_y - 1 - y_evt;
        const std::size_t total_ev = eventos.size();
        const std::size_t desde =
            (total_ev > static_cast<std::size_t>(lineas_evt))
                ? (total_ev - static_cast<std::size_t>(lineas_evt))
                : 0;
        for (std::size_t i = desde; i < total_ev && y_evt < max_y - 1; ++i, ++y_evt) {
            const std::string& ev = eventos[i];
            int color = 0;
            if (ev.rfind("[ALERTA]", 0) == 0 || ev.rfind("[ERROR]", 0) == 0) {
                color = 4;
            } else if (ev.rfind("[ROTACION]", 0) == 0 || ev.rfind("[AVISO]", 0) == 0) {
                color = 3;
            } else {
                color = 2;
            }
            if (color != 0) attron(COLOR_PAIR(color));
            mvprintw(y_evt, 1, "%s",
                     recortar_texto(ev.c_str(), static_cast<std::size_t>(max_x - 2)).c_str());
            if (color != 0) attroff(COLOR_PAIR(color));
        }
    }

    // 7. Pie de controles
    attron(COLOR_PAIR(1) | A_BOLD);
    mvhline(max_y - 1, 0, ' ', max_x);
    mvprintw(max_y - 1, 1, "[P] Pausar/Reanudar   [R] Reiniciar   [Q] Salir");
    attroff(COLOR_PAIR(1) | A_BOLD);

    refresh();
}

int ejecutar_modo_texto_sin_tty(pid_t pid_hijo,
                                int fd_evt_lectura,
                                EstadoCompartido* shm) {
    std::string buf_pipe;
    std::deque<std::string> eventos;
    EstadoCompartido est{};
    std::uint64_t ultima_sec = 0;
    bool hijo_caido = false;
    int codigo_hijo = 0;

    while (!senal_salida_recibida()) {
        leer_eventos_pipe(fd_evt_lectura, buf_pipe, eventos);
        while (!eventos.empty()) {
            std::cout << eventos.front() << "\n";
            eventos.pop_front();
        }

        if (!hijo_caido && verificar_estado_hijo(pid_hijo, hijo_caido, codigo_hijo)) {
            copiar_snapshot_shm(shm, est);
            break;
        }

        copiar_snapshot_shm(shm, est);
        if (est.secuencia != ultima_sec) {
            ultima_sec = est.secuencia;
            std::cout << "[VIVO] t=" << est.tiempo_activo_s
                      << "s lineas=" << est.total_lineas
                      << " validas=" << est.lineas_validas
                      << " 4xx=" << est.errores_4xx
                      << " 5xx=" << est.errores_5xx
                      << " tasa=" << est.tasa_lineas_seg << " lin/s"
                      << " rot=" << est.rotaciones_detectadas << "\n"
                      << std::flush;
        }

        if (est.terminado) {
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(150));
    }

    leer_eventos_pipe(fd_evt_lectura, buf_pipe, eventos);
    while (!eventos.empty()) {
        std::cout << eventos.front() << "\n";
        eventos.pop_front();
    }
    return hijo_caido ? codigo_hijo : 0;
}

}  // namespace

int ejecutar_ui_viva(pid_t pid_hijo,
                     int fd_cmd_escritura,
                     int fd_evt_lectura,
                     EstadoCompartido* shm,
                     const std::vector<std::string>& /*archivos*/,
                     int num_hilos) {
    if (!isatty(STDIN_FILENO) || !isatty(STDOUT_FILENO)) {
        return ejecutar_modo_texto_sin_tty(pid_hijo, fd_evt_lectura, shm);
    }

    if (initscr() == nullptr) {
        return ejecutar_modo_texto_sin_tty(pid_hijo, fd_evt_lectura, shm);
    }

    cbreak();
    noecho();
    nodelay(stdscr, TRUE);
    keypad(stdscr, TRUE);
    curs_set(0);

    if (has_colors()) {
        start_color();
        use_default_colors();
        init_pair(1, COLOR_WHITE, COLOR_BLUE);
        init_pair(2, COLOR_GREEN, -1);
        init_pair(3, COLOR_YELLOW, -1);
        init_pair(4, COLOR_RED, -1);
    }

    std::string buf_pipe;
    std::deque<std::string> eventos;
    EstadoCompartido est{};
    bool hijo_caido = false;
    int codigo_hijo = 0;
    bool salir = false;

    while (!salir && !senal_salida_recibida()) {
        leer_eventos_pipe(fd_evt_lectura, buf_pipe, eventos);

        if (!hijo_caido) {
            verificar_estado_hijo(pid_hijo, hijo_caido, codigo_hijo);
        }

        copiar_snapshot_shm(shm, est);
        dibujar_ui_ncurses(est, eventos, pid_hijo, num_hilos, hijo_caido, codigo_hijo);

        const int ch = getch();
        if (ch >= 0 && ch <= 255) {
            const int low = std::tolower(ch);
            if (low == 'q') {
                enviar_comando_hijo(fd_cmd_escritura, CMD_SALIR);
                salir = true;
            } else if (low == 'p') {
                enviar_comando_hijo(fd_cmd_escritura, CMD_PAUSAR);
            } else if (low == 'r') {
                enviar_comando_hijo(fd_cmd_escritura, CMD_REINICIAR);
            }
        }

        if (!salir) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
    }

    endwin();
    return 0;
}

}  // namespace logpulse
