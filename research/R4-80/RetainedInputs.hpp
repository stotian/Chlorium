#pragma once
#include "../R4-78/ComputeLease.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <type_traits>
#include <vector>

namespace chlorium::research::sharedmoves {

// The caller owns the buffers and holds a current ComputeLease throughout upload.
class RetainedInputs {
    struct Stream {
        GLuint buffer = 0;
        std::size_t capacity = 0;
        std::size_t valid = 0;
        std::vector<std::byte> shadow;

        void invalidate() noexcept {
            buffer = 0;
            capacity = valid = 0;
            shadow.clear();
        }
    };
    struct Range { std::size_t begin, end; };
    static constexpr std::size_t maxRanges = 16;
    static constexpr std::size_t mergeGap = 64;
    std::array<Stream, 3> streams_;

public:
    std::uint64_t uploadedBytes = 0, reusedBytes = 0;

    void invalidate() noexcept {
        for (auto& stream : streams_) stream.invalidate();
    }

    template<class T>
    void upload(GLuint buffer, unsigned binding, std::span<const T> values) {
        static_assert(std::is_trivially_copyable_v<T>);
        using canonicaldraw::check;
        constexpr unsigned bindings[] = {1, 2, 5};
        constexpr std::size_t strides[] = {64, 48, 4};
        std::size_t index = 0;
        while (index < 3 && bindings[index] != binding) ++index;
        check(index < 3 && sizeof(T) == strides[index] && buffer != 0 &&
              !values.empty() && values.size() <= 16384, "retained input stream");

        // A buffer used for another stream can no longer match its old shadow.
        for (std::size_t i = 0; i < streams_.size(); ++i)
            if (i != index && streams_[i].buffer == buffer) streams_[i].invalidate();
        auto& stream = streams_[index];
        if (stream.buffer != buffer) stream.invalidate();
        const auto bytes = std::as_bytes(values);
        const auto size = bytes.size();
        try {
            // A discarded tail can never qualify after a shrink, even if the
            // allocation still contains the bytes of an older, larger batch.
            if (stream.shadow.size() < size) stream.shadow.resize(size);
            glBindBuffer(canonicaldraw::storage, buffer);
            std::size_t sent = 0;
            if (size > stream.capacity) {
                glBufferData(canonicaldraw::storage, static_cast<GLsizeiptr>(size),
                             bytes.data(), GL_DYNAMIC_DRAW);
                GLint64 allocated = -1;
                glGetBufferParameteri64v(canonicaldraw::storage, GL_BUFFER_SIZE, &allocated);
                check(allocated >= 0 && static_cast<std::uint64_t>(allocated) == size,
                      "retained input storage");
                stream.capacity = size;
                sent = size;
                std::memcpy(stream.shadow.data(), bytes.data(), size);
            } else if (size > stream.valid || std::memcmp(stream.shadow.data(),bytes.data(),size)) {
                std::array<Range, maxRanges> ranges{};
                std::size_t count = 0, pos = 0;
                bool full = false;
                const auto differs = [&](std::size_t i) {
                    return i >= stream.valid || std::memcmp(stream.shadow.data()+i,bytes.data()+i,sizeof(T));
                };
                while (pos < size) {
                    if (!differs(pos)) { pos+=sizeof(T); continue; }
                    const auto begin = pos;
                    do { pos+=sizeof(T); } while (pos < size && differs(pos));
                    if (count && begin - ranges[count - 1].end <= mergeGap) {
                        ranges[count - 1].end = pos;
                    } else {
                        if (count == maxRanges) { full = true; break; }
                        ranges[count++] = {begin, pos};
                    }
                }
                if (full) { ranges[0] = {0, size}; count = 1; }
                for (std::size_t i = 0; i < count; ++i) {
                    const auto [begin, end] = ranges[i];
                    glBufferSubData(canonicaldraw::storage, static_cast<GLintptr>(begin),
                                    static_cast<GLsizeiptr>(end - begin), bytes.data() + begin);
                    std::memcpy(stream.shadow.data()+begin,bytes.data()+begin,end-begin);
                    sent += end - begin;
                }
            }
            stream.buffer = buffer;
            stream.valid = size;
            glBindBufferBase(canonicaldraw::storage, binding, buffer);
            uploadedBytes += sent;
            reusedBytes += size - sent;
        } catch (...) {
            stream.invalidate();
            throw;
        }
    }
};

}
