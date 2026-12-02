#include "modulos.hpp"

#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <poll.h>
#include <string>
#include <sys/inotify.h>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace logpulse {

namespace {

std::string obtener_directorio_padre(const std::string& ruta) {
    std::size_t pos = ruta.find_last_of('/');
    if (pos == std::string::npos) return ".";
    if (pos == 0) return "/";
    return ruta.substr(0, pos);
}

std::string obtener_nombre_archivo(const std::string& ruta) {
    std::size_t pos = ruta.find_last_of('/');
    if (pos == std::string::npos) return ruta;
    return ruta.substr(pos + 1);
}

void drenar_lineas_nuevas(int fd, std::string& acumulado, BufferAcotado& buffer) {
    char buf[8192];
    while (true) {
        ssize_t leidos = ::read(fd, buf, sizeof(buf));
        if (leidos > 0) {
            acumulado.append(buf, static_cast<std::size_t>(leidos));
            std::size_t inicio = 0;
            while (true) {
                std::size_t fin_linea = acumulado.find('\n', inicio);
                if (fin_linea == std::string::npos) break;

                std::string linea = acumulado.substr(inicio, fin_linea - inicio);
                if (!linea.empty() && linea.back() == '\r') {
                    linea.pop_back();
                }
                if (!linea.empty()) {
                    buffer.producir(ItemBuffer{std::move(linea), false});
                }
                inicio = fin_linea + 1;
            }
            if (inicio > 0) {
                acumulado.erase(0, inicio);
            }
        } else if (leidos == 0) {
            break;
        } else {
            if (errno == EINTR) continue;
            break;
        }
    }
}

bool archivo_fue_rotado(int fd_actual, const std::string& ruta_archivo) {
    struct stat st_fd {};
    struct stat st_ruta {};
    if (::fstat(fd_actual, &st_fd) != 0) return false;
    if (::stat(ruta_archivo.c_str(), &st_ruta) != 0) return false;
    return (st_fd.st_ino != st_ruta.st_ino) || (st_fd.st_dev != st_ruta.st_dev);
}

void enviar_pildoras(BufferAcotado& buffer, int num_consumidores) {
    for (int i = 0; i < num_consumidores; ++i) {
        buffer.producir(ItemBuffer{"", true});
    }
}

}  // namespace

bool leer_archivo_vivo(const std::string& ruta_archivo,
                       BufferAcotado& buffer,
                       int num_consumidores,
                       const volatile std::sig_atomic_t& detener) {
    int fd_log = ::open(ruta_archivo.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd_log < 0) {
        enviar_pildoras(buffer, num_consumidores);
        return false;
    }

    // Posicionarse al final del archivo para consumir solo eventos nuevos en vivo
    ::lseek(fd_log, 0, SEEK_END);

    int fd_inotify = ::inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    if (fd_inotify < 0) {
        ::close(fd_log);
        enviar_pildoras(buffer, num_consumidores);
        return false;
    }

    std::string dir_padre = obtener_directorio_padre(ruta_archivo);
    std::string nombre_base = obtener_nombre_archivo(ruta_archivo);

    int wd_archivo = ::inotify_add_watch(
        fd_inotify, ruta_archivo.c_str(), IN_MODIFY | IN_ATTRIB | IN_DELETE_SELF | IN_MOVE_SELF);
    int wd_dir = ::inotify_add_watch(
        fd_inotify, dir_padre.c_str(), IN_CREATE | IN_MOVED_TO);

    if (wd_archivo < 0 && wd_dir < 0) {
        ::close(fd_inotify);
        ::close(fd_log);
        enviar_pildoras(buffer, num_consumidores);
        return false;
    }

    std::string linea_parcial;
    alignas(struct inotify_event) char buf_eventos[4096];

    struct pollfd pfd {};
    pfd.fd = fd_inotify;
    pfd.events = POLLIN;

    while (!detener) {
        int listo = ::poll(&pfd, 1, 250);
        if (listo < 0) {
            if (errno == EINTR) continue;
            break;
        }

        if (listo > 0 && (pfd.revents & POLLIN)) {
            while (true) {
                ssize_t len = ::read(fd_inotify, buf_eventos, sizeof(buf_eventos));
                if (len <= 0) break;

                for (char* ptr = buf_eventos; ptr < buf_eventos + len;) {
                    auto* ev = reinterpret_cast<struct inotify_event*>(ptr);
                    (void)nombre_base;
                    ptr += sizeof(struct inotify_event) + ev->len;
                }
            }
        }

        // 1. Drenar lo pendiente del descriptor actual desde donde iba
        drenar_lineas_nuevas(fd_log, linea_parcial, buffer);

        // 2. Comprobar primero si el archivo fue rotado (cambio de inodo)
        if (archivo_fue_rotado(fd_log, ruta_archivo)) {
            int nuevo_fd = ::open(ruta_archivo.c_str(), O_RDONLY | O_CLOEXEC);
            if (nuevo_fd >= 0) {
                drenar_lineas_nuevas(fd_log, linea_parcial, buffer);
                if (!linea_parcial.empty()) {
                    buffer.producir(ItemBuffer{std::move(linea_parcial), false});
                    linea_parcial.clear();
                }

                if (wd_archivo >= 0) {
                    ::inotify_rm_watch(fd_inotify, wd_archivo);
                }
                ::close(fd_log);
                fd_log = nuevo_fd;
                wd_archivo = ::inotify_add_watch(
                    fd_inotify, ruta_archivo.c_str(),
                    IN_MODIFY | IN_ATTRIB | IN_DELETE_SELF | IN_MOVE_SELF);

                drenar_lineas_nuevas(fd_log, linea_parcial, buffer);
            }
        } else {
            // 3. Si es el mismo inodo pero su tamanio se redujo, fue truncado (copytruncate)
            struct stat st_actual {};
            if (::fstat(fd_log, &st_actual) == 0) {
                off_t pos_actual = ::lseek(fd_log, 0, SEEK_CUR);
                if (pos_actual > st_actual.st_size) {
                    ::lseek(fd_log, 0, SEEK_SET);
                    linea_parcial.clear();
                    drenar_lineas_nuevas(fd_log, linea_parcial, buffer);
                }
            }
        }
    }

    // Drenaje final antes de salir
    drenar_lineas_nuevas(fd_log, linea_parcial, buffer);
    if (!linea_parcial.empty()) {
        buffer.producir(ItemBuffer{std::move(linea_parcial), false});
    }

    if (wd_archivo >= 0) ::inotify_rm_watch(fd_inotify, wd_archivo);
    if (wd_dir >= 0) ::inotify_rm_watch(fd_inotify, wd_dir);
    ::close(fd_inotify);
    ::close(fd_log);

    enviar_pildoras(buffer, num_consumidores);
    return true;
}

}  // namespace logpulse