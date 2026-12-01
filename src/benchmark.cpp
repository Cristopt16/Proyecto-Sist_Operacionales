#include <cerrno>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <fcntl.h>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace {

constexpr std::size_t TAM_BUFFER_READ = 64 * 1024;  // 64 KiB

struct ResultadoBench {
    std::string etiqueta;
    std::string clave_csv;
    bool ok = false;
    double tiempo_s = 0.0;
    std::uint64_t lineas = 0;
    double lineas_por_s = 0.0;
    long ru_minflt = 0;
    long ru_majflt = 0;
    long vm_rss_kb = 0;
    std::uint64_t bytes_leidos = 0;
};

long leer_vm_rss_kb() {
    std::ifstream status("/proc/self/status");
    if (!status.is_open()) {
        return -1;
    }
    std::string linea;
    while (std::getline(status, linea)) {
        if (linea.rfind("VmRSS:", 0) == 0) {
            std::istringstream iss(linea.substr(6));
            long kb = 0;
            if (iss >> kb) {
                return kb;
            }
            break;
        }
    }
    return -1;
}

ResultadoBench medir_mmap(const std::string& ruta) {
    ResultadoBench res;
    res.etiqueta = "mmap() + MADV_SEQUENTIAL";
    res.clave_csv = "mmap_madv_sequential";

    struct rusage ru_ini {};
    getrusage(RUSAGE_SELF, &ru_ini);
    const auto t_ini = std::chrono::steady_clock::now();

    const int fd = open(ruta.c_str(), O_RDONLY);
    if (fd < 0) {
        std::cerr << "Error (mmap): no se pudo abrir '" << ruta << "': "
                  << std::strerror(errno) << "\n";
        return res;
    }

    struct stat st {};
    if (fstat(fd, &st) != 0 || st.st_size < 0) {
        std::cerr << "Error (mmap): fstat fallo sobre '" << ruta << "': "
                  << std::strerror(errno) << "\n";
        close(fd);
        return res;
    }

    const auto size = static_cast<std::size_t>(st.st_size);
    std::uint64_t lineas = 0;
    void* mapped = nullptr;

    if (size > 0) {
        mapped = mmap(nullptr, size, PROT_READ, MAP_PRIVATE, fd, 0);
        if (mapped == MAP_FAILED) {
            std::cerr << "Error (mmap): mmap fallo: " << std::strerror(errno) << "\n";
            close(fd);
            return res;
        }

        (void)madvise(mapped, size, MADV_SEQUENTIAL);

        const char* datos = static_cast<const char*>(mapped);
        std::size_t pos = 0;
        while (pos < size) {
            const void* salto = std::memchr(datos + pos, '\n', size - pos);
            ++lineas;
            if (salto != nullptr) {
                pos = static_cast<std::size_t>(
                          static_cast<const char*>(salto) - datos) +
                      1;
            } else {
                pos = size;
            }
        }
    }

    const auto t_fin = std::chrono::steady_clock::now();
    struct rusage ru_fin {};
    getrusage(RUSAGE_SELF, &ru_fin);
    const long rss_kb = leer_vm_rss_kb();

    if (mapped != nullptr) {
        munmap(mapped, size);
    }
    close(fd);

    const std::chrono::duration<double> dt = t_fin - t_ini;
    res.ok = true;
    res.tiempo_s = dt.count();
    res.lineas = lineas;
    res.lineas_por_s = (res.tiempo_s > 0.0)
                           ? (static_cast<double>(lineas) / res.tiempo_s)
                           : 0.0;
    res.ru_minflt = ru_fin.ru_minflt - ru_ini.ru_minflt;
    res.ru_majflt = ru_fin.ru_majflt - ru_ini.ru_majflt;
    res.vm_rss_kb = rss_kb;
    res.bytes_leidos = static_cast<std::uint64_t>(size);
    return res;
}

ResultadoBench medir_read(const std::string& ruta) {
    ResultadoBench res;
    res.etiqueta = "open() + read() (64 KiB)";
    res.clave_csv = "open_read_64kib";

    struct rusage ru_ini {};
    getrusage(RUSAGE_SELF, &ru_ini);
    const auto t_ini = std::chrono::steady_clock::now();

    const int fd = open(ruta.c_str(), O_RDONLY);
    if (fd < 0) {
        std::cerr << "Error (read): no se pudo abrir '" << ruta << "': "
                  << std::strerror(errno) << "\n";
        return res;
    }

    std::vector<char> buffer(TAM_BUFFER_READ);
    std::uint64_t lineas = 0;
    std::uint64_t bytes_totales = 0;
    bool en_linea = false;

    for (;;) {
        const ssize_t n = read(fd, buffer.data(), buffer.size());
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            std::cerr << "Error (read): fallo de lectura: " << std::strerror(errno) << "\n";
            close(fd);
            return res;
        }
        if (n == 0) {
            break;
        }

        const auto leidos = static_cast<std::size_t>(n);
        bytes_totales += leidos;

        const char* datos = buffer.data();
        std::size_t pos = 0;
        while (pos < leidos) {
            const void* salto = std::memchr(datos + pos, '\n', leidos - pos);
            if (salto != nullptr) {
                ++lineas;
                en_linea = false;
                pos = static_cast<std::size_t>(
                          static_cast<const char*>(salto) - datos) +
                      1;
            } else {
                en_linea = true;
                pos = leidos;
            }
        }
    }

    if (en_linea) {
        ++lineas;
    }

    const auto t_fin = std::chrono::steady_clock::now();
    struct rusage ru_fin {};
    getrusage(RUSAGE_SELF, &ru_fin);
    const long rss_kb = leer_vm_rss_kb();

    close(fd);

    const std::chrono::duration<double> dt = t_fin - t_ini;
    res.ok = true;
    res.tiempo_s = dt.count();
    res.lineas = lineas;
    res.lineas_por_s = (res.tiempo_s > 0.0)
                           ? (static_cast<double>(lineas) / res.tiempo_s)
                           : 0.0;
    res.ru_minflt = ru_fin.ru_minflt - ru_ini.ru_minflt;
    res.ru_majflt = ru_fin.ru_majflt - ru_ini.ru_majflt;
    res.vm_rss_kb = rss_kb;
    res.bytes_leidos = bytes_totales;
    return res;
}

void imprimir_tabla(const std::string& ruta,
                    const ResultadoBench& r_mmap,
                    const ResultadoBench& r_read) {
    std::cout << "=== Comparativa E/S: mmap() vs read() ===\n"
              << "Archivo: " << ruta << " (" << r_mmap.bytes_leidos << " bytes)\n\n";

    std::cout << std::left << std::setw(26) << "Metodo"
              << std::right << std::setw(12) << "Tiempo (s)"
              << std::setw(12) << "Lineas"
              << std::setw(15) << "Lineas/s"
              << std::setw(12) << "ru_minflt"
              << std::setw(12) << "ru_majflt"
              << std::setw(13) << "VmRSS (kB)" << "\n";
    std::cout << std::string(102, '-') << "\n";

    auto imprimir_fila = [](const ResultadoBench& r) {
        std::cout << std::left << std::setw(26) << r.etiqueta
                  << std::right << std::fixed << std::setprecision(6)
                  << std::setw(12) << r.tiempo_s
                  << std::setw(12) << r.lineas
                  << std::setprecision(0) << std::setw(15) << r.lineas_por_s
                  << std::setw(12) << r.ru_minflt
                  << std::setw(12) << r.ru_majflt
                  << std::setw(13) << r.vm_rss_kb << "\n";
    };

    imprimir_fila(r_mmap);
    imprimir_fila(r_read);
}

bool guardar_csv(const std::string& ruta_csv,
                 const ResultadoBench& r_mmap,
                 const ResultadoBench& r_read) {
    std::ofstream out(ruta_csv, std::ios::out | std::ios::trunc);
    if (!out.is_open()) {
        std::cerr << "Error: no se pudo escribir CSV en '" << ruta_csv << "'\n";
        return false;
    }

    out << "metodo,tiempo_s,lineas,lineas_por_s,ru_minflt,ru_majflt,vm_rss_kb\n";
    auto escribir_fila = [&out](const ResultadoBench& r) {
        out << r.clave_csv << ","
            << std::fixed << std::setprecision(6) << r.tiempo_s << ","
            << r.lineas << ","
            << std::setprecision(2) << r.lineas_por_s << ","
            << r.ru_minflt << ","
            << r.ru_majflt << ","
            << r.vm_rss_kb << "\n";
    };

    escribir_fila(r_mmap);
    escribir_fila(r_read);
    return true;
}

void mostrar_uso(const char* prog) {
    std::cerr << "Uso: " << prog << " [--csv salida.csv] <archivo_log>\n";
}

}  // namespace

int main(int argc, char** argv) {
    std::string ruta_archivo;
    std::string ruta_csv;

    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--csv") {
            if (i + 1 >= argc) {
                mostrar_uso(argv[0]);
                return 2;
            }
            ruta_csv = argv[++i];
        } else if (arg == "-h" || arg == "--help") {
            mostrar_uso(argv[0]);
            return 0;
        } else if (!arg.empty() && arg[0] != '-') {
            ruta_archivo = arg;
        } else {
            mostrar_uso(argv[0]);
            return 2;
        }
    }

    if (ruta_archivo.empty()) {
        mostrar_uso(argv[0]);
        return 2;
    }

    // Ejecutamos primero read() (bajo VmRSS base) y luego mmap() para observar
    // sin contaminacion el impacto real de mmap() en ru_minflt y VmRSS.
    const ResultadoBench r_read = medir_read(ruta_archivo);
    if (!r_read.ok) {
        return 1;
    }

    const ResultadoBench r_mmap = medir_mmap(ruta_archivo);
    if (!r_mmap.ok) {
        return 1;
    }

    imprimir_tabla(ruta_archivo, r_mmap, r_read);

    if (r_mmap.lineas != r_read.lineas) {
        std::cerr << "Advertencia: discrepancia en conteo de lineas (mmap="
                  << r_mmap.lineas << ", read=" << r_read.lineas << ")\n";
        return 1;
    }

    if (!ruta_csv.empty() && !guardar_csv(ruta_csv, r_mmap, r_read)) {
        return 1;
    }

    return 0;
}
