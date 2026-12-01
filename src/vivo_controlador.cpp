#include "ipc.hpp"
#include "vivo.hpp"

#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <iostream>
#include <string>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
#include <vector>

namespace logpulse {

namespace {

volatile sig_atomic_t g_salir_solicitado = 0;
volatile sig_atomic_t g_sigchld_recibido = 0;

void manejar_salir(int /*sig*/) {
    g_salir_solicitado = 1;
}

void manejar_sigchld(int /*sig*/) {
    g_sigchld_recibido = 1;
}

void instalar_senales_padre() {
    struct sigaction sa_salir {};
    sa_salir.sa_handler = manejar_salir;
    sigemptyset(&sa_salir.sa_mask);
    sigaction(SIGINT, &sa_salir, nullptr);
    sigaction(SIGTERM, &sa_salir, nullptr);

    struct sigaction sa_chld {};
    sa_chld.sa_handler = manejar_sigchld;
    sigemptyset(&sa_chld.sa_mask);
    sa_chld.sa_flags = SA_RESTART | SA_NOCLDSTOP;
    sigaction(SIGCHLD, &sa_chld, nullptr);

    struct sigaction sa_ign {};
    sa_ign.sa_handler = SIG_IGN;
    sigemptyset(&sa_ign.sa_mask);
    sigaction(SIGPIPE, &sa_ign, nullptr);
}

void esperar_o_terminar_hijo(pid_t pid_hijo, bool& ya_cosechado, int& estado_salida) {
    if (ya_cosechado || pid_hijo <= 0) return;

    for (int i = 0; i < 20; ++i) {
        int st = 0;
        const pid_t res = waitpid(pid_hijo, &st, WNOHANG);
        if (res == pid_hijo) {
            ya_cosechado = true;
            estado_salida = st;
            return;
        }
        if (res < 0 && errno == ECHILD) {
            ya_cosechado = true;
            return;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }

    kill(pid_hijo, SIGTERM);
    int st = 0;
    while (waitpid(pid_hijo, &st, 0) < 0 && errno == EINTR) {
    }
    ya_cosechado = true;
    estado_salida = st;
}

}  // namespace

bool senal_salida_recibida() {
    return g_salir_solicitado != 0;
}

bool verificar_estado_hijo(pid_t pid_hijo, bool& termino, int& codigo_salida) {
    termino = false;
    codigo_salida = 0;
    if (g_sigchld_recibido == 0 || pid_hijo <= 0) {
        return false;
    }

    int st = 0;
    pid_t res = 0;
    do {
        res = waitpid(pid_hijo, &st, WNOHANG);
    } while (res < 0 && errno == EINTR);

    if (res == pid_hijo) {
        g_sigchld_recibido = 0;
        termino = true;
        if (WIFEXITED(st)) {
            codigo_salida = WEXITSTATUS(st);
        } else if (WIFSIGNALED(st)) {
            codigo_salida = 128 + WTERMSIG(st);
        }
        return true;
    }
    if (res < 0 && errno == ECHILD) {
        g_sigchld_recibido = 0;
        termino = true;
        return true;
    }
    return false;
}

int ejecutar_modo_vivo(const std::vector<std::string>& archivos, int num_hilos) {
    g_salir_solicitado = 0;
    g_sigchld_recibido = 0;
    instalar_senales_padre();

    const std::string nombre_shm = "/logpulse_shm_" + std::to_string(getpid());
    int fd_shm = -1;
    EstadoCompartido* shm = nullptr;
    if (!crear_memoria_compartida(nombre_shm, fd_shm, shm)) {
        return 1;
    }

    int pipe_cmd[2] = {-1, -1};
    int pipe_evt[2] = {-1, -1};
    if (pipe(pipe_cmd) != 0) {
        std::perror("pipe(cmd)");
        cerrar_memoria_compartida(nombre_shm, fd_shm, shm, true);
        return 1;
    }
    if (pipe(pipe_evt) != 0) {
        std::perror("pipe(evt)");
        close(pipe_cmd[0]);
        close(pipe_cmd[1]);
        cerrar_memoria_compartida(nombre_shm, fd_shm, shm, true);
        return 1;
    }

    const pid_t pid = fork();
    if (pid < 0) {
        std::perror("fork");
        close(pipe_cmd[0]);
        close(pipe_cmd[1]);
        close(pipe_evt[0]);
        close(pipe_evt[1]);
        cerrar_memoria_compartida(nombre_shm, fd_shm, shm, true);
        return 1;
    }

    if (pid == 0) {
        // Proceso hijo: trabajador de ingesta y analisis paralelo.
        close(pipe_cmd[1]);
        close(pipe_evt[0]);
        const int rc = ejecutar_trabajador_vivo(
            archivos, num_hilos, pipe_cmd[0], pipe_evt[1], shm);
        cerrar_memoria_compartida("", fd_shm, shm, false);
        return rc;
    }

    // Proceso padre: interfaz UI + control de ciclo de vida del hijo.
    close(pipe_cmd[0]);
    close(pipe_evt[1]);
    configurar_no_bloqueante(pipe_evt[0]);

    const int rc_ui = ejecutar_ui_viva(
        pid, pipe_cmd[1], pipe_evt[0], shm, archivos, num_hilos);

    const char cmd_salir = CMD_SALIR;
    if (write(pipe_cmd[1], &cmd_salir, 1) < 0) {
        // El trabajador pudo haber cerrado ya el extremo de lectura.
    }
    close(pipe_cmd[1]);
    close(pipe_evt[0]);

    bool ya_cosechado = false;
    int estado_salida = 0;
    esperar_o_terminar_hijo(pid, ya_cosechado, estado_salida);

    cerrar_memoria_compartida(nombre_shm, fd_shm, shm, true);
    return rc_ui;
}

}  // namespace logpulse
