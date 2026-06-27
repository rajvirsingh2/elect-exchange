// ======================================================================
//  exchange/gateway/frame.hpp
//  FrameAssembler<T> — reassembles a TCP byte stream into fixed-size POD
//  frames. TCP is a stream, not messages: a read() can deliver half a
//  frame, several frames, or a frame split across reads. This buffers the
//  remainder and emits exactly the complete frames available.
//
//  Pure logic, no sockets -> fully unit-testable by feeding byte chunks.
// ======================================================================
#pragma once

#include <cstddef>
#include <cstring>
#include <span>
#include <type_traits>
#include <vector>

namespace exchange::gateway {

template <typename T>
class FrameAssembler {
    static_assert(std::is_trivially_copyable_v<T>, "frame type must be trivially copyable");

  public:
    // Append bytes, then emit each newly-complete frame via sink(const T&).
    template <typename Sink>
    void feed(std::span<const std::byte> bytes, Sink&& sink) {
        buf_.insert(buf_.end(), bytes.begin(), bytes.end());

        std::size_t off = 0;
        while (buf_.size() - off >= sizeof(T)) {
            T frame;
            std::memcpy(&frame, buf_.data() + off, sizeof(T));
            off += sizeof(T);
            sink(frame);
        }
        if (off > 0) {
            buf_.erase(buf_.begin(), buf_.begin() + static_cast<std::ptrdiff_t>(off));
        }
    }

    // Bytes buffered awaiting a complete frame.
    [[nodiscard]] std::size_t pending() const noexcept { return buf_.size(); }
    void clear() noexcept { buf_.clear(); }

  private:
    std::vector<std::byte> buf_{};
};

}  // namespace exchange::gateway
