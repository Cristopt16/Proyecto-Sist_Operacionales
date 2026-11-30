#include "buffer.hpp"
#include "modulos.hpp"
#include "tipos.hpp"

#include <atomic>
#include <cassert>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace {

constexpr int NUM_CONSUMIDORES = 4;

void probar_archivo_normal(const std::string& ruta,
                           std::size_t capacidad_buffer,
                           std::size_t num_lineas) {
    {
        std::ofstream out(ruta, std::ios::binary);
        assert(out.is_open());
        for (std::size_t i = 0; i < num_lineas; ++i) {
            out << "192.168.1." << (i % 255)
                << " - - [24/Nov/2026:13:00:00 -0500] \"GET /api/item/" << i
                << " HTTP/1.1\" 200 " << (100 + i);
            if (i + 1 == num_lineas) {
                // Ultima linea sin '\n' final para verificar que no se pierda
            } else if (i % 3 == 0) {
                out << "\r\n";  // CRLF para verificar limpieza de '\r'
            } else {
                out << "\n";
            }
        }
    }

    logpulse::BufferAcotado buffer(capacidad_buffer);
    std::atomic<std::size_t> total_consumidas{0};
    std::atomic<std::size_t> pildoras_recibidas{0};
    std::atomic<bool> encontro_cr{false};
    std::mutex mutex_ultima;
    bool encontro_ultima_sin_nl = false;

    const std::string linea_final_esperada =
        "192.168.1." + std::to_string((num_lineas - 1) % 255) +
        " - - [24/Nov/2026:13:00:00 -0500] \"GET /api/item/" +
        std::to_string(num_lineas - 1) + " HTTP/1.1\" 200 " +
        std::to_string(100 + (num_lineas - 1));

    std::vector<std::thread> consumidores;
    consumidores.reserve(NUM_CONSUMIDORES);

    for (int t = 0; t < NUM_CONSUMIDORES; ++t) {
        consumidores.emplace_back([&]() {
            while (true) {
                logpulse::ItemBuffer item = buffer.consumir();
                if (item.es_pildora) {
                    pildoras_recibidas.fetch_add(1, std::memory_order_relaxed);
                    break;
                }
                if (!item.linea.empty() && item.linea.back() == '\r') {
                    encontro_cr.store(true, std::memory_order_relaxed);
                }
                if (item.linea == linea_final_esperada) {
                    std::lock_guard<std::mutex> lock(mutex_ultima);
                    encontro_ultima_sin_nl = true;
                }
                total_consumidas.fetch_add(1, std::memory_order_relaxed);
            }
        });
    }

    const bool ok =
        logpulse::leer_archivo_lote(ruta, buffer, NUM_CONSUMIDORES);

    for (auto& hilo : consumidores) {
        hilo.join();
    }

    std::remove(ruta.c_str());

    assert(ok);
    assert(total_consumidas.load() == num_lineas);
    assert(pildoras_recibidas.load() == static_cast<std::size_t>(NUM_CONSUMIDORES));
    assert(!encontro_cr.load());
    assert(encontro_ultima_sin_nl);
}

void probar_archivo_vacio(const std::string& ruta) {
    {
        std::ofstream out(ruta, std::ios::binary);
        assert(out.is_open());
    }

    logpulse::BufferAcotado buffer(16);
    std::atomic<std::size_t> total_consumidas{0};
    std::atomic<std::size_t> pildoras_recibidas{0};

    std::vector<std::thread> consumidores;
    consumidores.reserve(NUM_CONSUMIDORES);

    for (int t = 0; t < NUM_CONSUMIDORES; ++t) {
        consumidores.emplace_back([&]() {
            while (true) {
                logpulse::ItemBuffer item = buffer.consumir();
                if (item.es_pildora) {
                    pildoras_recibidas.fetch_add(1, std::memory_order_relaxed);
                    break;
                }
                total_consumidas.fetch_add(1, std::memory_order_relaxed);
            }
        });
    }

    const bool ok =
        logpulse::leer_archivo_lote(ruta, buffer, NUM_CONSUMIDORES);

    for (auto& hilo : consumidores) {
        hilo.join();
    }

    std::remove(ruta.c_str());

    assert(ok);
    assert(total_consumidas.load() == 0);
    assert(pildoras_recibidas.load() == static_cast<std::size_t>(NUM_CONSUMIDORES));
}

void probar_archivo_inexistente() {
    logpulse::BufferAcotado buffer(16);
    const bool ok = logpulse::leer_archivo_lote(
        "/tmp/logpulse_archivo_que_no_existe_12345.log",
        buffer,
        NUM_CONSUMIDORES);
    assert(!ok);
}

}  // namespace

int main() {
    probar_archivo_normal("/tmp/logpulse_test_small_buf.log", 64, 15000);
    probar_archivo_normal("/tmp/logpulse_test_default_buf.log",
                          logpulse::CAPACIDAD_BUFFER,
                          5000);
    probar_archivo_vacio("/tmp/logpulse_test_empty.log");
    probar_archivo_inexistente();

    std::cout << "Todas las pruebas de Integrante 2 pasaron correctamente.\n";
    return 0;
}
