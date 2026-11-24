#include "modulos.hpp"
#include <algorithm>

namespace logpulse {

void AcumuladorMetricas::registrar_valido(const RegistroLog& reg) {
    ++total_validas_;
    bytes_ += reg.bytes;

    if (reg.codigo_http >= 200 && reg.codigo_http < 300) {
        ++c2xx_;
    } else if (reg.codigo_http >= 300 && reg.codigo_http < 400) {
        ++c3xx_;
    } else if (reg.codigo_http >= 400 && reg.codigo_http < 500) {
        ++c4xx_;
    } else if (reg.codigo_http >= 500 && reg.codigo_http < 600) {
        ++c5xx_;
    }

    ++conteo_ips_[reg.ip];

    StatsUrl& st = stats_urls_[reg.url];
    ++st.conteo;
    if (reg.tiene_tiempo) {
        st.suma_tiempos += reg.tiempo_respuesta;
        ++st.conteo_con_tiempo;
    }
}

void AcumuladorMetricas::registrar_malformado() {
    ++malformadas_;
}

void AcumuladorMetricas::fusionar(const AcumuladorMetricas& otro) {
    total_validas_ += otro.total_validas_;
    malformadas_ += otro.malformadas_;
    c2xx_ += otro.c2xx_;
    c3xx_ += otro.c3xx_;
    c4xx_ += otro.c4xx_;
    c5xx_ += otro.c5xx_;
    bytes_ += otro.bytes_;

    for (const auto& [ip, cant] : otro.conteo_ips_) {
        conteo_ips_[ip] += cant;
    }

    for (const auto& [url, st_otro] : otro.stats_urls_) {
        StatsUrl& st = stats_urls_[url];
        st.conteo += st_otro.conteo;
        st.suma_tiempos += st_otro.suma_tiempos;
        st.conteo_con_tiempo += st_otro.conteo_con_tiempo;
    }
}

ResumenMetricas AcumuladorMetricas::generar_resumen(double duracion_segundos) const {
    ResumenMetricas res;
    res.total_peticiones = total_validas_;
    res.lineas_malformadas = malformadas_;
    res.http_2xx = c2xx_;
    res.http_3xx = c3xx_;
    res.http_4xx = c4xx_;
    res.http_5xx = c5xx_;
    res.bytes_totales = bytes_;
    res.tiempo_segundos = duracion_segundos;

    // 1. Top 10 IPs por numero de peticiones
    std::vector<EntradaRanking> ranking_ips;
    ranking_ips.reserve(conteo_ips_.size());
    for (const auto& [ip, cant] : conteo_ips_) {
        ranking_ips.push_back(EntradaRanking{ip, cant, 0.0});
    }
    std::sort(ranking_ips.begin(), ranking_ips.end(),
              [](const EntradaRanking& a, const EntradaRanking& b) {
                  if (a.conteo != b.conteo) return a.conteo > b.conteo;
                  return a.clave < b.clave;
              });
    if (ranking_ips.size() > 10) ranking_ips.resize(10);
    res.top_ips = std::move(ranking_ips);

    // 2. Preparar listas para Top 10 URLs mas solicitadas y Top 10 URLs mas lentas
    std::vector<EntradaRanking> ranking_urls;
    std::vector<EntradaRanking> ranking_lentas;
    ranking_urls.reserve(stats_urls_.size());
    ranking_lentas.reserve(stats_urls_.size());

    for (const auto& [url, st] : stats_urls_) {
        double promedio = (st.conteo_con_tiempo > 0)
                              ? (st.suma_tiempos / static_cast<double>(st.conteo_con_tiempo))
                              : 0.0;
        ranking_urls.push_back(EntradaRanking{url, st.conteo, promedio});
        if (st.conteo_con_tiempo > 0) {
            ranking_lentas.push_back(EntradaRanking{url, st.conteo_con_tiempo, promedio});
        }
    }

    std::sort(ranking_urls.begin(), ranking_urls.end(),
              [](const EntradaRanking& a, const EntradaRanking& b) {
                  if (a.conteo != b.conteo) return a.conteo > b.conteo;
                  return a.clave < b.clave;
              });
    if (ranking_urls.size() > 10) ranking_urls.resize(10);
    res.top_urls = std::move(ranking_urls);

    std::sort(ranking_lentas.begin(), ranking_lentas.end(),
              [](const EntradaRanking& a, const EntradaRanking& b) {
                  if (a.promedio_tiempo != b.promedio_tiempo) {
                      return a.promedio_tiempo > b.promedio_tiempo;
                  }
                  return a.clave < b.clave;
              });
    if (ranking_lentas.size() > 10) ranking_lentas.resize(10);
    res.top_urls_lentas = std::move(ranking_lentas);

    return res;
}

} // namespace logpulse