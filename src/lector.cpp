#include "modulos.hpp"

#include <cstddef>
#include <cstring>
#include <fcntl.h>
#include <string>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

namespace logpulse {

namespace {

void enviar_pildoras(BufferAcotado& buffer, int num_parseadores) {
    for (int i = 0; i < num_parseadores; ++i) {
        buffer.producir(ItemBuffer{"", true});
    }
}

}  // namespace

bool leer_archivo_lote(const std::string& ruta,
                       BufferAcotado& buffer,
                       int num_parseadores) {
    const int fd = open(ruta.c_str(), O_RDONLY);
    if (fd < 0) {
        return false;
    }

    struct stat info {};
    if (fstat(fd, &info) != 0 || info.st_size < 0) {
        close(fd);
        return false;
    }

    if (info.st_size == 0) {
        close(fd);
        enviar_pildoras(buffer, num_parseadores);
        return true;
    }

    const auto size = static_cast<std::size_t>(info.st_size);
    void* mapped = mmap(nullptr, size, PROT_READ, MAP_PRIVATE, fd, 0);
    if (mapped == MAP_FAILED) {
        close(fd);
        return false;
    }

    (void)madvise(mapped, size, MADV_SEQUENTIAL);

    const char* datos = static_cast<const char*>(mapped);
    std::size_t inicio = 0;

    while (inicio < size) {
        const void* salto = std::memchr(datos + inicio, '\n', size - inicio);
        std::size_t fin = 0;
        std::size_t siguiente = size;

        if (salto != nullptr) {
            fin = static_cast<std::size_t>(
                static_cast<const char*>(salto) - datos);
            siguiente = fin + 1;
        } else {
            fin = size;
            siguiente = size;
        }

        std::size_t longitud = fin - inicio;
        if (longitud > 0 && datos[inicio + longitud - 1] == '\r') {
            --longitud;
        }

        buffer.producir(ItemBuffer{std::string(datos + inicio, longitud), false});
        inicio = siguiente;
    }

    munmap(mapped, size);
    close(fd);

    enviar_pildoras(buffer, num_parseadores);
    return true;
}

}  // namespace logpulse
