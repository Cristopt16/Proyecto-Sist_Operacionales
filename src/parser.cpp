#include "modulos.hpp"

#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <string_view>

namespace logpulse {

namespace {

std::string_view recortar_espacios(std::string_view sv) {
    while (!sv.empty() && (sv.front() == ' ' || sv.front() == '\t' ||
                           sv.front() == '\r' || sv.front() == '\n')) {
        sv.remove_prefix(1);
    }
    while (!sv.empty() && (sv.back() == ' ' || sv.back() == '\t' ||
                           sv.back() == '\r' || sv.back() == '\n')) {
        sv.remove_suffix(1);
    }
    return sv;
}

bool parsear_entero(std::string_view sv, int& valor) {
    if (sv.empty()) {
        return false;
    }
    auto [ptr, ec] = std::from_chars(sv.data(), sv.data() + sv.size(), valor);
    return ec == std::errc() && ptr == sv.data() + sv.size();
}

bool parsear_uint64(std::string_view sv, std::uint64_t& valor) {
    if (sv.empty()) {
        return false;
    }
    auto [ptr, ec] = std::from_chars(sv.data(), sv.data() + sv.size(), valor);
    return ec == std::errc() && ptr == sv.data() + sv.size();
}

bool parsear_double(std::string_view sv, double& valor) {
    if (sv.empty() || sv.size() >= 64) {
        return false;
    }
    char buf[64];
    for (std::size_t i = 0; i < sv.size(); ++i) {
        buf[i] = sv[i];
    }
    buf[sv.size()] = '\0';

    char* fin = nullptr;
    valor = std::strtod(buf, &fin);
    return fin == buf + sv.size() && std::isfinite(valor) && valor >= 0.0;
}

}  // namespace

bool parsear_linea(std::string_view linea, RegistroLog& registro) {
    linea = recortar_espacios(linea);
    if (linea.empty()) {
        return false;
    }

    // 1. Extraer IP (primer token hasta el primer espacio)
    const std::size_t pos_espacio = linea.find(' ');
    if (pos_espacio == std::string_view::npos || pos_espacio == 0) {
        return false;
    }
    const std::string_view ip_sv = linea.substr(0, pos_espacio);

    // 2. Extraer timestamp entre '[' y ']'
    const std::size_t pos_corchete_ini = linea.find('[', pos_espacio);
    if (pos_corchete_ini == std::string_view::npos) {
        return false;
    }
    const std::size_t pos_corchete_fin = linea.find(']', pos_corchete_ini + 1);
    if (pos_corchete_fin == std::string_view::npos) {
        return false;
    }
    const std::string_view timestamp_sv =
        linea.substr(pos_corchete_ini + 1, pos_corchete_fin - pos_corchete_ini - 1);
    if (timestamp_sv.empty()) {
        return false;
    }

    // 3. Extraer peticion entre comillas: "METODO /ruta?query HTTP/1.1"
    const std::size_t pos_comilla_ini = linea.find('"', pos_corchete_fin + 1);
    if (pos_comilla_ini == std::string_view::npos) {
        return false;
    }
    const std::size_t pos_comilla_fin = linea.find('"', pos_comilla_ini + 1);
    if (pos_comilla_fin == std::string_view::npos) {
        return false;
    }

    const std::string_view peticion_sv =
        linea.substr(pos_comilla_ini + 1, pos_comilla_fin - pos_comilla_ini - 1);
    const std::size_t sp1 = peticion_sv.find(' ');
    if (sp1 == std::string_view::npos || sp1 == 0) {
        return false;
    }
    const std::string_view metodo_sv = peticion_sv.substr(0, sp1);

    const std::string_view resto_pet = recortar_espacios(peticion_sv.substr(sp1 + 1));
    const std::size_t sp2 = resto_pet.find(' ');
    const std::string_view ruta_completa =
        (sp2 == std::string_view::npos) ? resto_pet : resto_pet.substr(0, sp2);
    if (ruta_completa.empty()) {
        return false;
    }

    // Limpiar query string (?...) para agrupar rutas base
    const std::size_t pos_query = ruta_completa.find('?');
    const std::string_view ruta_base = (pos_query == std::string_view::npos)
                                           ? ruta_completa
                                           : ruta_completa.substr(0, pos_query);
    if (ruta_base.empty()) {
        return false;
    }

    // 4. Extraer codigo de estado HTTP y bytes tras la segunda comilla
    const std::string_view cola = recortar_espacios(linea.substr(pos_comilla_fin + 1));
    const std::size_t sp_cod = cola.find(' ');
    if (sp_cod == std::string_view::npos) {
        return false;
    }
    const std::string_view codigo_sv = cola.substr(0, sp_cod);

    int codigo_estado = 0;
    if (!parsear_entero(codigo_sv, codigo_estado) ||
        codigo_estado < 100 || codigo_estado > 599) {
        return false;
    }

    const std::string_view tras_codigo = recortar_espacios(cola.substr(sp_cod + 1));
    const std::size_t sp_bytes = tras_codigo.find(' ');
    const std::string_view bytes_sv =
        (sp_bytes == std::string_view::npos) ? tras_codigo : tras_codigo.substr(0, sp_bytes);

    std::uint64_t bytes = 0;
    if (bytes_sv == "-") {
        bytes = 0;
    } else if (!parsear_uint64(bytes_sv, bytes)) {
        return false;
    }

    // 5. Extraer tiempo de respuesta opcional ($request_time en segundos -> ms)
    double latencia_ms = 0.0;
    const std::size_t ultima_comilla = linea.rfind('"');
    if (ultima_comilla != std::string_view::npos && ultima_comilla > pos_comilla_fin) {
        const std::string_view final_sv = recortar_espacios(linea.substr(ultima_comilla + 1));
        double tiempo_seg = 0.0;
        if (!final_sv.empty() && parsear_double(final_sv, tiempo_seg)) {
            latencia_ms = tiempo_seg * 1000.0;
        }
    } else if (sp_bytes != std::string_view::npos) {
        const std::string_view extra_sv = recortar_espacios(tras_codigo.substr(sp_bytes + 1));
        double tiempo_seg = 0.0;
        if (!extra_sv.empty() && parsear_double(extra_sv, tiempo_seg)) {
            latencia_ms = tiempo_seg * 1000.0;
        }
    }

    registro.ip.assign(ip_sv.data(), ip_sv.size());
    registro.timestamp.assign(timestamp_sv.data(), timestamp_sv.size());
    registro.metodo.assign(metodo_sv.data(), metodo_sv.size());
    registro.ruta.assign(ruta_base.data(), ruta_base.size());
    registro.codigo_estado = codigo_estado;
    registro.bytes = bytes;
    registro.latencia_ms = latencia_ms;

    return true;
}

}  // namespace logpulse
