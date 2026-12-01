#include "modulos.hpp"

#include <charconv>
#include <cstdlib>

namespace logpulse {

namespace {

std::string_view recortar_espacios(std::string_view sv) {
    while (!sv.empty() && (sv.front() == ' ' || sv.front() == '\t' || sv.front() == '\r' || sv.front() == '\n')) {
        sv.remove_prefix(1);
    }
    while (!sv.empty() && (sv.back() == ' ' || sv.back() == '\t' || sv.back() == '\r' || sv.back() == '\n')) {
        sv.remove_suffix(1);
    }
    return sv;
}

bool parsear_entero(std::string_view sv, int& valor) {
    if (sv.empty()) return false;
    auto [ptr, ec] = std::from_chars(sv.data(), sv.data() + sv.size(), valor);
    return ec == std::errc() && ptr == sv.data() + sv.size();
}

bool parsear_uint64(std::string_view sv, std::uint64_t& valor) {
    if (sv.empty()) return false;
    auto [ptr, ec] = std::from_chars(sv.data(), sv.data() + sv.size(), valor);
    return ec == std::errc() && ptr == sv.data() + sv.size();
}

bool parsear_double(std::string_view sv, double& valor) {
    if (sv.empty() || sv.size() >= 64) return false;
    char buf[64];
    for (std::size_t i = 0; i < sv.size(); ++i) {
        buf[i] = sv[i];
    }
    buf[sv.size()] = '\0';

    char* fin = nullptr;
    valor = std::strtod(buf, &fin);
    return fin == buf + sv.size() && valor >= 0.0;
}

}  // namespace

bool parsear_linea(std::string_view linea, RegistroLog& registro) {
    linea = recortar_espacios(linea);
    if (linea.empty()) return false;

    // 1. Extraer IP
    std::size_t pos_espacio = linea.find(' ');
    if (pos_espacio == std::string_view::npos || pos_espacio == 0) return false;
    std::string_view ip_sv = linea.substr(0, pos_espacio);

    // 2. Extraer timestamp entre '[' y ']'
    std::size_t pos_corchete_ini = linea.find('[', pos_espacio);
    if (pos_corchete_ini == std::string_view::npos) return false;
    std::size_t pos_corchete_fin = linea.find(']', pos_corchete_ini + 1);
    if (pos_corchete_fin == std::string_view::npos) return false;
    std::string_view fecha_sv = linea.substr(pos_corchete_ini + 1, pos_corchete_fin - pos_corchete_ini - 1);
    if (fecha_sv.empty()) return false;

    // 3. Extraer metodo y ruta entre comillas: "METODO /ruta?query HTTP/1.1"
    std::size_t pos_comilla_ini = linea.find('"', pos_corchete_fin + 1);
    if (pos_comilla_ini == std::string_view::npos) return false;
    std::size_t pos_comilla_fin = linea.find('"', pos_comilla_ini + 1);
    if (pos_comilla_fin == std::string_view::npos) return false;

    std::string_view peticion_sv = linea.substr(pos_comilla_ini + 1, pos_comilla_fin - pos_comilla_ini - 1);
    std::size_t sp1 = peticion_sv.find(' ');
    if (sp1 == std::string_view::npos || sp1 == 0) return false;
    std::string_view metodo_sv = peticion_sv.substr(0, sp1);

    std::string_view resto_pet = peticion_sv.substr(sp1 + 1);
    std::size_t sp2 = resto_pet.find(' ');
    std::string_view url_completa = (sp2 == std::string_view::npos) ? resto_pet : resto_pet.substr(0, sp2);
    if (url_completa.empty()) return false;

    // Eliminar query string (?...) para agrupar rutas base
    std::size_t pos_query = url_completa.find('?');
    std::string_view url_base = (pos_query == std::string_view::npos)
                                    ? url_completa
                                    : url_completa.substr(0, pos_query);
    if (url_base.empty()) return false;

    // 4. Extraer codigo HTTP y bytes tras la segunda comilla
    std::string_view cola = recortar_espacios(linea.substr(pos_comilla_fin + 1));
    std::size_t sp_cod = cola.find(' ');
    if (sp_cod == std::string_view::npos) return false;
    std::string_view codigo_sv = cola.substr(0, sp_cod);

    int codigo_estado = 0;
    if (!parsear_entero(codigo_sv, codigo_estado) || codigo_estado < 100 || codigo_estado > 599) {
        return false;
    }

    std::string_view tras_codigo = recortar_espacios(cola.substr(sp_cod + 1));
    std::size_t sp_bytes = tras_codigo.find(' ');
    std::string_view bytes_sv = (sp_bytes == std::string_view::npos)
                                    ? tras_codigo
                                    : tras_codigo.substr(0, sp_bytes);

    std::uint64_t bytes = 0;
    if (bytes_sv == "-") {
        bytes = 0;
    } else if (!parsear_uint64(bytes_sv, bytes)) {
        return false;
    }

    // 5. Extraer latencia opcional tras la ultima comilla (en ms o segundos segun el log)
    double latencia_ms = 0.0;
    std::size_t ultima_comilla = linea.rfind('"');
    if (ultima_comilla != std::string_view::npos && ultima_comilla > pos_comilla_fin) {
        std::string_view final_sv = recortar_espacios(linea.substr(ultima_comilla + 1));
        if (!final_sv.empty()) {
            double valor_tiempo = 0.0;
            if (parsear_double(final_sv, valor_tiempo)) {
                latencia_ms = valor_tiempo;
            }
        }
    }

    registro.ip.assign(ip_sv.data(), ip_sv.size());
    registro.timestamp.assign(fecha_sv.data(), fecha_sv.size());
    registro.metodo.assign(metodo_sv.data(), metodo_sv.size());
    registro.ruta.assign(url_base.data(), url_base.size());
    registro.codigo_estado = codigo_estado;
    registro.bytes = bytes;
    registro.latencia_ms = latencia_ms;

    return true;
}

}  // namespace logpulse