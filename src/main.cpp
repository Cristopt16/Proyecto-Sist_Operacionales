// LogPulse - Fase 1 (Avance): orquestacion en modo lote, un solo proceso.
// Uso: ./logpulse [-m lote|vivo] [-t N] archivo1 [archivo2 ...]
//
// Modelo: 1 hilo lector (leer_archivo_lote) -> BufferAcotado -> N hilos parseadores.
// Cada parseador usa su propio AcumuladorMetricas (sin contencion); se fusionan
// en el hilo principal despues de join(), por lo que no hacen falta mutex extra.

#include "buffer.hpp"
#include "modulos.hpp"
#include "tipos.hpp"

#include <sys/stat.h>
#include <unistd.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

using namespace logpulse;

namespace {

struct Opciones {
    std::string modo = "lote";
    int hilos = HILOS_POR_DEFECTO;
    std::vector<std::string> archivos;
};

void mostrar_uso(const char* prog) {
    std::cerr << "Uso: " << prog << " [-m lote|vivo] [-t N] archivo1 [archivo2 ...]\n"
              << "  -m  modo de ejecucion (por defecto: lote)\n"
              << "  -t  hilos parseadores, " << MIN_HILOS << ".." << MAX_HILOS
              << " (por defecto: " << HILOS_POR_DEFECTO << ")\n";
}

// Devuelve false si los argumentos son invalidos (ya imprime el motivo).
bool parsear_argumentos(int argc, char** argv, Opciones& op) {
    int c;
    opterr = 0;  // mensajes de error propios
    while ((c = getopt(argc, argv, "m:t:")) != -1) {
        switch (c) {
            case 'm':
                op.modo = optarg;
                if (op.modo != "lote" && op.modo != "vivo") {
                    std::cerr << "Error: modo invalido '" << op.modo << "' (use lote|vivo)\n";
                    return false;
                }
                break;
            case 't': {
                char* fin = nullptr;
                long v = std::strtol(optarg, &fin, 10);
                if (*optarg == '\0' || *fin != '\0' || v < MIN_HILOS || v > MAX_HILOS) {
                    std::cerr << "Error: -t debe ser un entero entre " << MIN_HILOS
                              << " y " << MAX_HILOS << "\n";
                    return false;
                }
                op.hilos = static_cast<int>(v);
                break;
            }
            default:
                std::cerr << "Error: opcion desconocida o sin argumento\n";
                return false;
        }
    }
    for (int i = optind; i < argc; ++i) op.archivos.emplace_back(argv[i]);
    if (op.archivos.empty()) {
        std::cerr << "Error: falta al menos un archivo de log\n";
        return false;
    }
    return true;
}

// Consume hasta recibir una pildora venenosa; acumula en su acumulador local.
void hilo_parseador(BufferAcotado& buffer, AcumuladorMetricas& acc) {
    for (;;) {
        ItemBuffer item = buffer.consumir();
        if (item.es_pildora) break;
        RegistroLog reg;
        if (parsear_linea(item.linea, reg)) {
            acc.registrar_valido(reg);
        } else {
            acc.registrar_malformado();
        }
    }
}

// Procesa un archivo con 1 lector + n parseadores y fusiona el resultado en 'total'.
bool procesar_archivo(const std::string& ruta, int n, AcumuladorMetricas& total) {
    // Pre-chequeo: evita lanzar hilos si el archivo no existe, no es regular o no es legible.
    struct stat st {};
    if (stat(ruta.c_str(), &st) != 0) {
        std::perror(("No se puede acceder a '" + ruta + "'").c_str());
        return false;
    }
    if (!S_ISREG(st.st_mode)) {
        std::cerr << "Error: '" << ruta << "' no es un archivo regular\n";
        return false;
    }
    if (access(ruta.c_str(), R_OK) != 0) {
        std::perror(("No se puede leer '" + ruta + "'").c_str());
        return false;
    }

    BufferAcotado buffer(CAPACIDAD_BUFFER);
    std::vector<AcumuladorMetricas> locales(static_cast<std::size_t>(n));
    std::vector<std::thread> parseadores;
    parseadores.reserve(static_cast<std::size_t>(n));

    for (int i = 0; i < n; ++i) {
        parseadores.emplace_back(hilo_parseador, std::ref(buffer),
                                 std::ref(locales[static_cast<std::size_t>(i)]));
    }

    bool lector_ok = false;
    std::thread lector([&]() {
        lector_ok = leer_archivo_lote(ruta, buffer, n);
        if (!lector_ok) {
            // Garantiza que los parseadores terminen si leer_archivo_lote falla antes de enviar pildoras.
            for (int i = 0; i < n; ++i) {
                buffer.producir(ItemBuffer{"", true});
            }
        }
    });

    lector.join();
    for (auto& t : parseadores) t.join();

    if (!lector_ok) {
        std::cerr << "Error al leer '" << ruta << "' en modo lote\n";
        return false;
    }

    for (const auto& acc : locales) total.fusionar(acc);  // un solo hilo: sin carreras
    return true;
}

void imprimir_ranking(const char* titulo, const std::vector<EntradaRanking>& v) {
    std::cout << titulo << "\n";
    int pos = 1;
    for (const auto& e : v) {
        std::cout << "  " << pos++ << ". " << e.clave << "  (" << e.conteo << ")\n";
    }
}

void imprimir_resumen(const ResumenMetricas& r, double segundos) {
    std::cout << "=== LogPulse - Resumen ===\n"
              << "Lineas totales:     " << r.total_lineas << "\n"
              << "Lineas validas:     " << r.lineas_validas << "\n"
              << "Lineas malformadas: " << r.lineas_malformadas << "\n"
              << "Bytes transferidos: " << r.total_bytes << "\n"
              << "Errores 4xx:        " << r.errores_4xx << "\n"
              << "Errores 5xx:        " << r.errores_5xx << "\n"
              << "Tiempo:             " << segundos << " s\n"
              << "Conteo por codigo HTTP:\n";
    for (const auto& [codigo, n] : r.conteo_por_codigo) {
        std::cout << "  " << codigo << ": " << n << "\n";
    }
    imprimir_ranking("Top IPs:", r.top_ips);
    imprimir_ranking("Top rutas:", r.top_rutas);
}

}  // namespace

int main(int argc, char** argv) {
    Opciones op;
    if (!parsear_argumentos(argc, argv, op)) {
        mostrar_uso(argv[0]);
        return 2;
    }
    if (op.modo == "vivo") {
        std::cerr << "El modo vivo aun no esta disponible (Fase 2).\n";
        return 2;
    }

    const auto inicio = std::chrono::steady_clock::now();
    AcumuladorMetricas total;
    int fallidos = 0;

    for (const auto& ruta : op.archivos) {  // Fase 1: archivos en secuencia
        if (!procesar_archivo(ruta, op.hilos, total)) ++fallidos;
    }

    const std::chrono::duration<double> dt = std::chrono::steady_clock::now() - inicio;
    imprimir_resumen(total.generar_resumen(10), dt.count());
    return fallidos == 0 ? 0 : 1;
}