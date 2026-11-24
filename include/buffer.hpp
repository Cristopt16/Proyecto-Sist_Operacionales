#ifndef LOGPULSE_BUFFER_HPP
#define LOGPULSE_BUFFER_HPP

#include "tipos.hpp"

#include <condition_variable>
#include <cstddef>
#include <mutex>
#include <vector>

namespace logpulse {

class BufferAcotado {
public:
    explicit BufferAcotado(std::size_t capacidad = CAPACIDAD_BUFFER);

    BufferAcotado(const BufferAcotado&) = delete;
    BufferAcotado& operator=(const BufferAcotado&) = delete;

    void producir(ItemBuffer item);
    ItemBuffer consumir();

private:
    std::vector<ItemBuffer> datos_;
    std::size_t capacidad_;
    std::size_t cabeza_;
    std::size_t cola_;
    std::size_t cantidad_;
    std::mutex mutex_;
    std::condition_variable no_lleno_;
    std::condition_variable no_vacio_;
};

}  // namespace logpulse

#endif  // LOGPULSE_BUFFER_HPP
