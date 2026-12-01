#include "modulos.hpp"

#include <algorithm>

namespace logpulse {

void AcumuladorMetricas::registrar_valido(const RegistroLog& registro) {
    ++lineas_validas_;
    total_bytes_ += registro.bytes;

    if (registro.codigo_estado >= 400 && registro.codigo_estado < 500) {
        ++errores_4xx_;
    } else if (registro.codigo_estado >= 500 && registro.codigo_estado < 600) {
        ++errores_5xx_;
    }

    ++conteo_codigos_[registro.codigo_estado];
    ++conteo_ips_[registro.ip];
    ++conteo_rutas_[registro.ruta];
}

void AcumuladorMetricas::registrar_malformado() {
    ++lineas_malformadas_;
}

void AcumuladorMetricas::fusionar(const AcumuladorMetricas& otro) {
    lineas_validas_ += otro.lineas_validas_;
    lineas_malformadas_ += otro.lineas_malformadas_;
    total_bytes_ += otro.total_bytes_;
    errores_4xx_ += otro.errores_4xx_;
    errores_5xx_ += otro.errores_5xx_;

    for (const auto& [codigo, cant] : otro.conteo_codigos_) {
        conteo_codigos_[codigo] += cant;
    }

    for (const auto& [ip, cant] : otro.conteo_ips_) {
        conteo_ips_[ip] += cant;
    }

    for (const auto& [ruta, cant] : otro.conteo_rutas_) {
        conteo_rutas_[ruta] += cant;
    }
}

ResumenMetricas AcumuladorMetricas::generar_resumen(std::size_t top_n) const {
    ResumenMetricas res;
    res.total_lineas = lineas_validas_ + lineas_malformadas_;
    res.lineas_validas = lineas_validas_;
    res.lineas_malformadas = lineas_malformadas_;
    res.total_bytes = total_bytes_;
    res.errores_4xx = errores_4xx_;
    res.errores_5xx = errores_5xx_;

    for (const auto& [codigo, cant] : conteo_codigos_) {
        res.conteo_por_codigo[codigo] = cant;
    }

    auto construir_top = [top_n](const std::unordered_map<std::string, std::uint64_t>& mapa) {
        std::vector<EntradaRanking> ranking;
        ranking.reserve(mapa.size());
        for (const auto& [clave, cant] : mapa) {
            ranking.push_back(EntradaRanking{clave, cant});
        }
        std::sort(ranking.begin(), ranking.end(),
                  [](const EntradaRanking& a, const EntradaRanking& b) {
                      if (a.conteo != b.conteo) return a.conteo > b.conteo;
                      return a.clave < b.clave;
                  });
        if (ranking.size() > top_n) {
            ranking.resize(top_n);
        }
        return ranking;
    };

    res.top_ips = construir_top(conteo_ips_);
    res.top_rutas = construir_top(conteo_rutas_);

    return res;
}

}  // namespace logpulse