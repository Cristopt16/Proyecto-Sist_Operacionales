#include "modulos.hpp"

#include <fstream>
#include <string>

namespace logpulse {

namespace {

std::string escapar_csv(const std::string& texto) {
    bool requiere_comillas = false;
    for (char c : texto) {
        if (c == ',' || c == '"' || c == '\n' || c == '\r') {
            requiere_comillas = true;
            break;
        }
    }
    if (!requiere_comillas) return texto;

    std::string salida;
    salida.reserve(texto.size() + 4);
    salida.push_back('"');
    for (char c : texto) {
        if (c == '"') salida.push_back('"');
        salida.push_back(c);
    }
    salida.push_back('"');
    return salida;
}

}  // namespace

bool exportar_resumen_csv(const std::string& ruta_csv,
                          const ResumenMetricas& resumen) {
    std::ofstream out(ruta_csv, std::ios::out | std::ios::trunc);
    if (!out.is_open()) {
        return false;
    }

    out << "seccion,clave,valor\n";
    out << "resumen,total_lineas," << resumen.total_lineas << "\n";
    out << "resumen,lineas_validas," << resumen.lineas_validas << "\n";
    out << "resumen,lineas_malformadas," << resumen.lineas_malformadas << "\n";
    out << "resumen,total_bytes," << resumen.total_bytes << "\n";
    out << "resumen,errores_4xx," << resumen.errores_4xx << "\n";
    out << "resumen,errores_5xx," << resumen.errores_5xx << "\n";

    for (const auto& [codigo, conteo] : resumen.conteo_por_codigo) {
        out << "codigo_http," << codigo << "," << conteo << "\n";
    }

    for (const auto& item : resumen.top_ips) {
        out << "top_ip," << escapar_csv(item.clave) << "," << item.conteo << "\n";
    }

    for (const auto& item : resumen.top_rutas) {
        out << "top_ruta," << escapar_csv(item.clave) << "," << item.conteo << "\n";
    }

    out.flush();
    return out.good();
}

}  // namespace logpulse