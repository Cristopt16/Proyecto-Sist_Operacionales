#ifndef LOGPULSE_TIPOS_HPP
#define LOGPULSE_TIPOS_HPP

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace logpulse {

inline constexpr std::size_t CAPACIDAD_BUFFER = 4096;
inline constexpr int MIN_HILOS = 1;
inline constexpr int MAX_HILOS = 16;
inline constexpr int HILOS_POR_DEFECTO = 4;

struct RegistroLog {
    std::string ip;
    std::string timestamp;
    std::string metodo;
    std::string ruta;
    int codigo_estado = 0;
    std::uint64_t bytes = 0;
    double latencia_ms = 0.0;
};

struct ItemBuffer {
    std::string linea;
    bool es_pildora = false;
};

struct EntradaRanking {
    std::string clave;
    std::uint64_t conteo = 0;
};

struct ResumenMetricas {
    std::uint64_t total_lineas = 0;
    std::uint64_t lineas_validas = 0;
    std::uint64_t lineas_malformadas = 0;
    std::uint64_t total_bytes = 0;
    std::uint64_t errores_4xx = 0;
    std::uint64_t errores_5xx = 0;
    std::map<int, std::uint64_t> conteo_por_codigo;
    std::vector<EntradaRanking> top_ips;
    std::vector<EntradaRanking> top_rutas;
};

}  // namespace logpulse

#endif  // LOGPULSE_TIPOS_HPP
