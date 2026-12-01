#ifndef LOGPULSE_VIVO_HPP
#define LOGPULSE_VIVO_HPP

#include "ipc.hpp"

#include <string>
#include <sys/types.h>
#include <vector>

namespace logpulse {

// Orquestador principal de Fase 2: crea memoria compartida, pipes, maneja SIGCHLD y hace fork().
int ejecutar_modo_vivo(const std::vector<std::string>& archivos, int num_hilos);

// Proceso hijo: realiza tailing con soporte de rotacion y lanza N hilos parseadores.
int ejecutar_trabajador_vivo(const std::vector<std::string>& archivos,
                             int num_hilos,
                             int fd_cmd_lectura,
                             int fd_evt_escritura,
                             EstadoCompartido* shm);

// Proceso padre: muestra metricas en vivo con ncurses (o texto si no hay TTY) y envia comandos.
int ejecutar_ui_viva(pid_t pid_hijo,
                     int fd_cmd_escritura,
                     int fd_evt_lectura,
                     EstadoCompartido* shm,
                     const std::vector<std::string>& archivos,
                     int num_hilos);

// Helpers de estado de senales/proceso hijo consultados desde la UI.
bool senal_salida_recibida();
bool verificar_estado_hijo(pid_t pid_hijo, bool& termino, int& codigo_salida);

}  // namespace logpulse

#endif  // LOGPULSE_VIVO_HPP
