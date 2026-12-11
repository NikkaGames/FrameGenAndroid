#pragma once
#include <array>
#include <cerrno>
#include <cstdint>
#include <sys/socket.h>

namespace match {
constexpr int width = 96, height = 48, block = 6, steps = 9;
constexpr int cols = width / block, rows = height / block;
using Image = std::array<uint8_t, width * height>;
using Grid = std::array<uint8_t, cols * rows>;
struct Pair { Image older, newer; };

inline bool read_all(int fd, void* bytes, size_t size) {
    auto data = static_cast<char*>(bytes);
    while (size) {
        ssize_t n = recv(fd, data, size, 0);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return false;
        data += n;
        size -= n;
    }
    return true;
}

inline bool send_all(int fd, const void* bytes, size_t size) {
    auto data = static_cast<const char*>(bytes);
    while (size) {
        ssize_t n = send(fd, data, size, MSG_NOSIGNAL);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return false;
        data += n;
        size -= n;
    }
    return true;
}
}
