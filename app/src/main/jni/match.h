#pragma once
#include <array>
#include <cerrno>
#include <cstdint>
#include <sys/socket.h>

namespace match {
constexpr int width = 96, height = 48, block = 8, reach = 4;
constexpr int side = 2 * reach + 1, steps = side * side;
constexpr int cols = width / block, rows = height / block, picks = 7;
using Image = std::array<uint8_t, width * height>;
struct Pair { Image older, newer; };
// Older-to-newer displacement in eighths of an image pixel.
struct Shift { int16_t x, y; };
// Likely camera motions, best match first.
using Motion = std::array<Shift, picks>;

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
