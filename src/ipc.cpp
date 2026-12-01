#include "ipc.hpp"

#include <cerrno>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <new>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

namespace logpulse {

bool crear_memoria_compartida(const std::string& nombre,
                              int& fd_out,
                              EstadoCompartido*& ptr_out) {
    fd_out = -1;
    ptr_out = nullptr;

    shm_unlink(nombre.c_str());
    const int fd = shm_open(nombre.c_str(), O_CREAT | O_EXCL | O_RDWR, 0600);
    if (fd < 0) {
        std::perror("shm_open");
        return false;
    }

    if (ftruncate(fd, static_cast<off_t>(sizeof(EstadoCompartido))) != 0) {
        std::perror("ftruncate");
        close(fd);
        shm_unlink(nombre.c_str());
        return false;
    }

    void* mem = mmap(nullptr, sizeof(EstadoCompartido), PROT_READ | PROT_WRITE,
                     MAP_SHARED, fd, 0);
    if (mem == MAP_FAILED) {
        std::perror("mmap");
        close(fd);
        shm_unlink(nombre.c_str());
        return false;
    }

    auto* estado = new (mem) EstadoCompartido();

    pthread_mutexattr_t attr;
    if (pthread_mutexattr_init(&attr) != 0) {
        munmap(mem, sizeof(EstadoCompartido));
        close(fd);
        shm_unlink(nombre.c_str());
        return false;
    }

    pthread_mutexattr_setpshared(&attr, PTHREAD_PROCESS_SHARED);
    pthread_mutexattr_setrobust(&attr, PTHREAD_MUTEX_ROBUST);

    const int rc = pthread_mutex_init(&estado->mutex, &attr);
    pthread_mutexattr_destroy(&attr);
    if (rc != 0) {
        munmap(mem, sizeof(EstadoCompartido));
        close(fd);
        shm_unlink(nombre.c_str());
        return false;
    }

    estado->mutex_inicializado = true;
    fd_out = fd;
    ptr_out = estado;
    return true;
}

void cerrar_memoria_compartida(const std::string& nombre,
                               int fd,
                               EstadoCompartido* ptr,
                               bool desvincular) {
    if (ptr != nullptr) {
        if (desvincular && ptr->mutex_inicializado) {
            pthread_mutex_destroy(&ptr->mutex);
            ptr->mutex_inicializado = false;
        }
        munmap(ptr, sizeof(EstadoCompartido));
    }
    if (fd >= 0) {
        close(fd);
    }
    if (desvincular && !nombre.empty()) {
        shm_unlink(nombre.c_str());
    }
}

void bloquear_shm(EstadoCompartido* ptr) {
    if (ptr == nullptr) return;
    const int rc = pthread_mutex_lock(&ptr->mutex);
    if (rc == EOWNERDEAD) {
        pthread_mutex_consistent(&ptr->mutex);
    }
}

void desbloquear_shm(EstadoCompartido* ptr) {
    if (ptr == nullptr) return;
    pthread_mutex_unlock(&ptr->mutex);
}

bool configurar_no_bloqueante(int fd) {
    const int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0) {
        return false;
    }
    return fcntl(fd, F_SETFL, flags | O_NONBLOCK) == 0;
}

void enviar_evento_pipe(int fd_pipe, const std::string& mensaje) {
    if (fd_pipe < 0 || mensaje.empty()) return;
    std::string linea = mensaje;
    if (linea.back() != '\n') {
        linea.push_back('\n');
    }
    std::size_t escrito = 0;
    while (escrito < linea.size()) {
        const ssize_t n =
            write(fd_pipe, linea.data() + escrito, linea.size() - escrito);
        if (n > 0) {
            escrito += static_cast<std::size_t>(n);
        } else if (n < 0 && errno == EINTR) {
            continue;
        } else {
            break;  // EAGAIN / EPIPE: evitar bloquear el trabajador
        }
    }
}

}  // namespace logpulse
