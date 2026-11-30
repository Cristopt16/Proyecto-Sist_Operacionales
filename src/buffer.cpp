#include "buffer.hpp"

#include <stdexcept>
#include <utility>

namespace logpulse {

BufferAcotado::BufferAcotado(std::size_t capacidad)
    : datos_(capacidad == 0
                 ? throw std::invalid_argument(
                       "La capacidad del buffer debe ser mayor que cero")
                 : capacidad),
      capacidad_(capacidad),
      cabeza_(0),
      cola_(0),
      cantidad_(0) {}

void BufferAcotado::producir(ItemBuffer item) {
    std::unique_lock<std::mutex> lock(mutex_);
    no_lleno_.wait(lock, [this]() { return cantidad_ < capacidad_; });

    datos_[cola_] = std::move(item);
    cola_ = (cola_ + 1) % capacidad_;
    ++cantidad_;

    lock.unlock();
    no_vacio_.notify_one();
}

ItemBuffer BufferAcotado::consumir() {
    std::unique_lock<std::mutex> lock(mutex_);
    no_vacio_.wait(lock, [this]() { return cantidad_ > 0; });

    ItemBuffer item = std::move(datos_[cabeza_]);
    cabeza_ = (cabeza_ + 1) % capacidad_;
    --cantidad_;

    lock.unlock();
    no_lleno_.notify_one();
    return item;
}

}  // namespace logpulse
