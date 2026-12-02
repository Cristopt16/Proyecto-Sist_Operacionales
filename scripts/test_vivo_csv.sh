#!/usr/bin/env bash
set -euo pipefail

mkdir -p logs

cat << 'CPP' > /tmp/test_vivo_csv.cpp
#include "modulos.hpp"
#include <chrono>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <thread>

int main() {
    using namespace logpulse;

    const std::string ruta_log = "logs/vivo_test.log";
    const std::string ruta_csv = "logs/salida_prueba.csv";

    {
        std::ofstream f(ruta_log, std::ios::trunc);
        f << "10.0.0.1 - - [01/Dec/2026:21:00:00 -0500] \"GET /vieja HTTP/1.1\" 200 100 \"-\" \"curl\" 0.010\n";
    }

    BufferAcotado buffer(64);
    volatile std::sig_atomic_t detener = 0;

    std::thread hilo_lector([&]() {
        leer_archivo_vivo(ruta_log, buffer, 1, detener);
    });

    std::this_thread::sleep_for(std::chrono::milliseconds(300));

    {
        std::ofstream f(ruta_log, std::ios::app);
        f << "192.168.1.10 - - [01/Dec/2026:21:00:01 -0500] \"GET /api/v1/usuarios?id=1 HTTP/1.1\" 200 512 \"-\" \"curl\" 0.025\n";
        f << "192.168.1.20 - - [01/Dec/2026:21:00:02 -0500] \"POST /login HTTP/1.1\" 401 128 \"-\" \"curl\" 0.040\n";
    }

    std::this_thread::sleep_for(std::chrono::milliseconds(300));

    std::rename(ruta_log.c_str(), "logs/vivo_test.log.1");
    {
        std::ofstream f(ruta_log, std::ios::trunc);
        f << "192.168.1.10 - - [01/Dec/2026:21:00:03 -0500] \"GET /api/v1/usuarios?id=2 HTTP/1.1\" 500 256 \"-\" \"curl\" 0.120\n";
    }

    std::this_thread::sleep_for(std::chrono::milliseconds(400));
    detener = 1;
    hilo_lector.join();

    AcumuladorMetricas acc;
    while (true) {
        ItemBuffer item = buffer.consumir();
        if (item.es_pildora) break;
        RegistroLog reg;
        if (parsear_linea(item.linea, reg)) {
            acc.registrar_valido(reg);
        } else {
            acc.registrar_malformado();
        }
    }

    ResumenMetricas res = acc.generar_resumen(5);
    std::cout << "Lineas capturadas en vivo (esperadas = 3): " << res.lineas_validas << "\n";

    if (exportar_resumen_csv(ruta_csv, res)) {
        std::cout << "CSV generado correctamente en " << ruta_csv << "\n";
    }
    return 0;
}
CPP

g++ -std=c++17 -Wall -Wextra -pedantic -O2 -Iinclude -pthread \
    /tmp/test_vivo_csv.cpp src/lector_vivo.cpp src/csv.cpp src/buffer.cpp src/parser.cpp src/metricas.cpp \
    -o /tmp/test_vivo_csv

/tmp/test_vivo_csv
cat logs/salida_prueba.csv

rm -f /tmp/test_vivo_csv /tmp/test_vivo_csv.cpp logs/vivo_test.log logs/vivo_test.log.1 logs/salida_prueba.csv
