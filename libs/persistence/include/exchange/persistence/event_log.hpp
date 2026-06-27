// ======================================================================
//  exchange/persistence/event_log.hpp
//  Append-only, immutable event log — the source of truth. State is a fold
//  over these records. Writes are sequential (no random access); replay
//  walks records in order and dispatches by header type.
//
//  In-memory the log is a contiguous byte buffer (8-aligned base), so a
//  production reader can mmap the file and reinterpret records in place
//  (true zero-copy). The portable visitor below decodes via memcpy, which
//  is alignment-safe and still cheap.
// ======================================================================
#pragma once

#include "exchange/persistence/events.hpp"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <span>
#include <vector>

namespace exchange::persistence {

class EventLog {
  public:
    explicit EventLog(std::uint64_t startSeq = 0) noexcept : nextSeq_{startSeq} {}

    // Append one typed event. Assigns the next sequence number, stamps the
    // header, and copies header + payload to the tail. Returns the seq used.
    template <typename Payload>
    std::uint64_t append(EventType type, std::uint16_t version, std::uint64_t ts_ns,
                         const Payload& payload) {
        static_assert(std::is_trivially_copyable_v<Payload>,
                      "event payloads must be trivially copyable");
        const std::uint32_t len = static_cast<std::uint32_t>(sizeof(EventHeader) + sizeof(Payload));
        const std::uint64_t seq = nextSeq_++;

        EventHeader h{static_cast<std::uint16_t>(type), version, len, seq, ts_ns};

        const std::size_t off = buf_.size();
        buf_.resize(off + len);
        std::memcpy(buf_.data() + off, &h, sizeof(h));
        std::memcpy(buf_.data() + off + sizeof(h), &payload, sizeof(Payload));
        ++count_;
        return seq;
    }

    // --- Raw access (sequential I/O) --------------------------------------
    [[nodiscard]] std::span<const std::byte> bytes() const noexcept {
        return {buf_.data(), buf_.size()};
    }
    [[nodiscard]] std::size_t   recordCount() const noexcept { return count_; }
    [[nodiscard]] std::uint64_t nextSeq() const noexcept { return nextSeq_; }
    [[nodiscard]] bool          empty() const noexcept { return count_ == 0; }

    // --- Persistence ------------------------------------------------------
    bool writeToFile(const std::filesystem::path& path) const {
        std::ofstream os(path, std::ios::binary | std::ios::trunc);
        if (!os) return false;
        os.write(reinterpret_cast<const char*>(buf_.data()),
                 static_cast<std::streamsize>(buf_.size()));
        return static_cast<bool>(os);
    }

    static EventLog loadFromFile(const std::filesystem::path& path) {
        EventLog log;
        std::ifstream is(path, std::ios::binary | std::ios::ate);
        if (!is) return log;
        const std::streamsize size = is.tellg();
        is.seekg(0);
        log.buf_.resize(static_cast<std::size_t>(size));
        if (size > 0) {
            is.read(reinterpret_cast<char*>(log.buf_.data()), size);
        }
        log.reindex();
        return log;
    }

    // --- Replay -----------------------------------------------------------
    // Invoke visitor(const EventHeader&, std::span<const std::byte> payload)
    // for every record, in append order.
    template <typename Visitor>
    void replay(Visitor&& visit) const {
        std::size_t pos = 0;
        while (pos + sizeof(EventHeader) <= buf_.size()) {
            EventHeader h{};
            std::memcpy(&h, buf_.data() + pos, sizeof(h));
            if (h.len < sizeof(EventHeader) || pos + h.len > buf_.size()) {
                break;  // truncated/corrupt tail — stop (recovery point)
            }
            const std::byte* p = buf_.data() + pos + sizeof(EventHeader);
            visit(h, std::span<const std::byte>{p, h.len - sizeof(EventHeader)});
            pos += h.len;
        }
    }

    // Decode a payload span back to a typed value (alignment-safe).
    template <typename Payload>
    [[nodiscard]] static Payload decode(std::span<const std::byte> payload) noexcept {
        static_assert(std::is_trivially_copyable_v<Payload>);
        Payload out{};
        std::memcpy(&out, payload.data(), sizeof(Payload));
        return out;
    }

  private:
    // Rebuild count_/nextSeq_ from a freshly-loaded buffer.
    void reindex() {
        count_   = 0;
        nextSeq_ = 0;
        std::size_t pos = 0;
        while (pos + sizeof(EventHeader) <= buf_.size()) {
            EventHeader h{};
            std::memcpy(&h, buf_.data() + pos, sizeof(h));
            if (h.len < sizeof(EventHeader) || pos + h.len > buf_.size()) break;
            ++count_;
            nextSeq_ = h.seq + 1;
            pos += h.len;
        }
    }

    std::vector<std::byte> buf_{};
    std::size_t            count_{0};
    std::uint64_t          nextSeq_{0};
};

}  // namespace exchange::persistence
