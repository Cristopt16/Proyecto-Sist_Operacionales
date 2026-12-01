#ifndef LOGPULSE_IPC_HPP
#define LOGPULSE_IPC_HPP

#include <cstddef>
#include <cstdint>
#include <pthread.h>
#include <string>

namespace logpulse {

inline constexpr std::size_t MAX_CODIGOS_SHM = 32;
inline constexpr std::size_t MAX_TOP_SHM = 10;
inline constexpr std::size_t MAX_CLAVE_SHM = 128;
inline constexpr std::size_t MAX_RUTA_SHM = 256;

inline constexpr char CMD_PAUSAR = 'P';
inline constexpr char CMD_REINICIAR = 'R';
inline constexpr char CMD_SALIR = 'Q';

struct CodigoConteoShm {
    int codigo = 0;
    std::uint64_t conteo = 0;
};

struct EntradaRankingShm {
    char clave[MAX_CLAVE_SHM] = {};
    std::uint64_t conteo = 0;
};

// Estructura POD en memoria compartida POSIX (sin punteros de heap locales).
struct EstadoCompartido {
    pthread_mutex_t mutex;
    bool mutex_inicializado = false;
    std::uint64_t secuencia = 0;

    std::uint64_t total_lineas = 0;
    std::uint64_t lineas_validas = 0;
    std::uint64_t lineas_malformadas = 0;
    std::uint64_t total_bytes = 0;
    std::uint64_t errores_4xx = 0;
    std::uint64_t errores_5xx = 0;

    double latencia_promedio_ms = 0.0;
    double latencia_max_ms = 0.0;
    double tasa_lineas_seg = 0.0;
    double tiempo_activo_s = 0.0;

    std::uint64_t rotaciones_detectadas = 0;
    bool trabajador_activo = false;
    bool pausado = false;
    bool terminado = false;
    char archivo_actual[MAX_RUTA_SHM] = {};

    std::size_t num_codigos = 0;
    CodigoConteoShm codigos[MAX_CODIGOS_SHM] = {};

    std::size_t num_top_ips = 0;
    EntradaRankingShm top_ips[MAX_TOP_SHM] = {};

    std::size_t num_top_rutas = 0;
    EntradaRankingShm top_rutas[MAX_TOP_SHM] = {};
};

bool crear_memoria_compartida(const std::string& nombre,
                              int& fd_out,
                              EstadoCompartido*& ptr_out);

void cerrar_memoria_compartida(const std::string& nombre,
                               int fd,
                               EstadoCompartido* ptr,
                               bool desvincular);

void bloquear_shm(EstadoCompartido* ptr);
void desbloquear_shm(EstadoCompartido* ptr);

bool configurar_no_bloqueante(int fd);
void enviar_evento_pipe(int fd_pipe, const std::string& mensaje);

}  // namespace logpulse

#endif  // LOGPULSE_IPC_HPP
