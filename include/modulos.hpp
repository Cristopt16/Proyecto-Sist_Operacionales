#ifndef LOGPULSE_MODULOS_HPP
#define LOGPULSE_MODULOS_HPP

#include "buffer.hpp"
#include "tipos.hpp"

#include <csignal>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>

namespace logpulse {

class AcumuladorMetricas {
public:
    void registrar_valido(const RegistroLog& registro);
    void registrar_malformado();
    void fusionar(const AcumuladorMetricas& otro);
    ResumenMetricas generar_resumen(std::size_t top_n = 10) const;

private:
    std::uint64_t lineas_validas_ = 0;
    std::uint64_t lineas_malformadas_ = 0;
    std::uint64_t total_bytes_ = 0;
    std::uint64_t errores_4xx_ = 0;
    std::uint64_t errores_5xx_ = 0;
    std::unordered_map<int, std::uint64_t> conteo_codigos_;
    std::unordered_map<std::string, std::uint64_t> conteo_ips_;
    std::unordered_map<std::string, std::uint64_t> conteo_rutas_;
};

bool parsear_linea(std::string_view linea, RegistroLog& registro);

bool leer_archivo_lote(const std::string& ruta_archivo,
                       BufferAcotado& buffer,
                       int num_consumidores);

bool leer_archivo_vivo(const std::string& ruta_archivo,
                       BufferAcotado& buffer,
                       int num_consumidores,
                       const volatile std::sig_atomic_t& detener);

bool exportar_resumen_csv(const std::string& ruta_csv,
                          const ResumenMetricas& resumen);

}  // namespace logpulse

#endif  // LOGPULSE_MODULOS_HPP