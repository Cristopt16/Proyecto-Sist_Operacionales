#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <iostream>
#include <random>
#include <string>
#include <thread>
#include <vector>

namespace {

struct OpcionesGen {
    long long cantidad = 1000000;
    int tasa_por_seg = 0;  // 0 = maxima velocidad (modo lote)
    bool rotar = false;
    long long limite_rotacion = 250000;
    std::string ruta_salida = "logs/access.log";
};

void mostrar_uso(const char* prog) {
    std::cerr << "Uso: " << prog
              << " [-n cantidad] [-o archivo_salida] [-r lineas_por_seg] [--rotar] [archivo_salida]\n"
              << "Ejemplos:\n"
              << "  " << prog << " -n 1000000 logs/access.log\n"
              << "  " << prog << " -n 1000000 -o logs/access.log\n"
              << "  " << prog << " -n 10000 -r 500 --rotar -o logs/access.log\n";
}

bool parsear_ll(const char* texto, long long& valor) {
    if (texto == nullptr || *texto == '\0') {
        return false;
    }
    char* fin = nullptr;
    valor = std::strtoll(texto, &fin, 10);
    return *fin == '\0';
}

bool parsear_args(int argc, char* argv[], OpcionesGen& opts) {
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "-n") {
            if (i + 1 >= argc || !parsear_ll(argv[++i], opts.cantidad) || opts.cantidad <= 0) {
                return false;
            }
        } else if (arg == "-o") {
            if (i + 1 >= argc) {
                return false;
            }
            opts.ruta_salida = argv[++i];
            if (opts.ruta_salida.empty()) {
                return false;
            }
        } else if (arg == "-r") {
            long long tasa = 0;
            if (i + 1 >= argc || !parsear_ll(argv[++i], tasa) || tasa < 0) {
                return false;
            }
            opts.tasa_por_seg = static_cast<int>(tasa);
        } else if (arg == "--rotar") {
            opts.rotar = true;
        } else if (arg == "-h" || arg == "--help") {
            return false;
        } else if (!arg.empty() && arg[0] != '-') {
            opts.ruta_salida = arg;
        } else {
            return false;
        }
    }
    return true;
}

std::string timestamp_actual() {
    const std::time_t ahora = std::time(nullptr);
    std::tm tm_local{};
    localtime_r(&ahora, &tm_local);
    char buf[64];
    std::strftime(buf, sizeof(buf), "%d/%b/%Y:%H:%M:%S %z", &tm_local);
    return std::string(buf);
}

}  // namespace

int main(int argc, char* argv[]) {
    OpcionesGen opts;
    if (!parsear_args(argc, argv, opts)) {
        mostrar_uso(argv[0]);
        return 1;
    }

    const std::vector<std::string> ips = {
        "192.168.1.10", "192.168.1.24", "10.0.0.5", "10.0.0.42",
        "172.16.4.18", "181.54.12.90", "190.24.88.11", "200.118.45.3",
        "45.230.12.77", "186.84.19.102", "8.8.8.8", "1.1.1.1"
    };

    const std::vector<std::string> metodos = {
        "GET", "GET", "GET", "GET", "POST", "PUT", "DELETE"
    };

    const std::vector<std::string> urls_base = {
        "/", "/index.html", "/api/v1/usuarios", "/api/v1/productos",
        "/api/v1/ordenes", "/api/v1/reportes/pesado", "/login",
        "/static/app.js", "/static/styles.css", "/api/v1/busqueda",
        "/api/v1/checkout", "/health"
    };

    const std::vector<std::string> queries = {
        "", "", "", "?page=1", "?page=2&limit=50", "?id=104",
        "?id=982", "?q=laptop", "?sort=desc", "?token=abc123xyz"
    };

    const std::vector<int> codigos = {
        200, 200, 200, 200, 200, 201, 204, 301, 302,
        400, 401, 403, 404, 404, 500, 502, 503
    };

    const std::vector<std::string> agentes = {
        "Mozilla/5.0 (X11; Linux x86_64)",
        "curl/8.5.0",
        "Mozilla/5.0 (Windows NT 10.0; Win64; x64)",
        "python-requests/2.31.0"
    };

    std::mt19937_64 rng(42);  // Semilla fija para pruebas reproducibles
    std::uniform_int_distribution<std::size_t> dist_ip(0, ips.size() - 1);
    std::uniform_int_distribution<std::size_t> dist_met(0, metodos.size() - 1);
    std::uniform_int_distribution<std::size_t> dist_url(0, urls_base.size() - 1);
    std::uniform_int_distribution<std::size_t> dist_qry(0, queries.size() - 1);
    std::uniform_int_distribution<std::size_t> dist_cod(0, codigos.size() - 1);
    std::uniform_int_distribution<std::size_t> dist_agt(0, agentes.size() - 1);
    std::uniform_int_distribution<int> dist_bytes(120, 65535);
    std::uniform_int_distribution<int> dist_anomalia(1, 100);
    std::uniform_real_distribution<double> dist_tiempo_rapido(0.002, 0.150);
    std::uniform_real_distribution<double> dist_tiempo_lento(0.450, 2.800);

    // Buffer amplio de salida declarado antes del ofstream para garantizar vida util
    std::vector<char> file_buf(1 << 20);
    std::ofstream out;
    out.rdbuf()->pubsetbuf(file_buf.data(), static_cast<std::streamsize>(file_buf.size()));
    out.open(opts.ruta_salida, std::ios::out | std::ios::trunc);
    if (!out.is_open()) {
        std::cerr << "Error: no se pudo abrir " << opts.ruta_salida << "\n";
        return 1;
    }

    std::string ts = timestamp_actual();
    long long escritas_archivo = 0;
    int indice_rotacion = 1;

    for (long long i = 0; i < opts.cantidad; ++i) {
        if (i % 10000 == 0) {
            ts = timestamp_actual();
        }

        const int tipo = dist_anomalia(rng);
        if (tipo == 1) {
            // 1% lineas malformadas para validar resiliencia
            out << "LINEA_CORRUPTA_SIN_FORMATO_VALIDO_" << i << "\n";
        } else {
            const std::string& ip = ips[dist_ip(rng)];
            const std::string& metodo = metodos[dist_met(rng)];
            const std::string& url = urls_base[dist_url(rng)];
            const std::string& query = queries[dist_qry(rng)];
            const int codigo = codigos[dist_cod(rng)];
            const int bytes = (codigo == 204 || codigo == 304) ? 0 : dist_bytes(rng);
            const std::string& agente = agentes[dist_agt(rng)];

            const double tiempo =
                (url == "/api/v1/reportes/pesado" || url == "/api/v1/checkout")
                    ? dist_tiempo_lento(rng)
                    : dist_tiempo_rapido(rng);

            char linea[512];
            if (tipo == 2) {
                // 1% formato combinado clasico sin $request_time al final
                std::snprintf(linea, sizeof(linea),
                              "%s - - [%s] \"%s %s%s HTTP/1.1\" %d %d \"-\" \"%s\"\n",
                              ip.c_str(), ts.c_str(), metodo.c_str(),
                              url.c_str(), query.c_str(), codigo, bytes, agente.c_str());
            } else {
                // 98% formato combinado completo con $request_time
                std::snprintf(linea, sizeof(linea),
                              "%s - - [%s] \"%s %s%s HTTP/1.1\" %d %d \"-\" \"%s\" %.3f\n",
                              ip.c_str(), ts.c_str(), metodo.c_str(),
                              url.c_str(), query.c_str(), codigo, bytes, agente.c_str(), tiempo);
            }
            out << linea;
        }

        ++escritas_archivo;

        if (opts.rotar && escritas_archivo >= opts.limite_rotacion && (i + 1) < opts.cantidad) {
            out.close();
            const std::string nombre_rotado =
                opts.ruta_salida + "." + std::to_string(indice_rotacion++);
            std::rename(opts.ruta_salida.c_str(), nombre_rotado.c_str());
            out.open(opts.ruta_salida, std::ios::out | std::ios::trunc);
            if (!out.is_open()) {
                std::cerr << "Error al reabrir archivo tras rotacion\n";
                return 1;
            }
            escritas_archivo = 0;
        }

        if (opts.tasa_por_seg > 0 && ((i + 1) % opts.tasa_por_seg == 0)) {
            out.flush();
            std::this_thread::sleep_for(std::chrono::seconds(1));
        }
    }

    out.close();
    std::cout << "Generadas " << opts.cantidad << " lineas en " << opts.ruta_salida << "\n";
    return 0;
}
