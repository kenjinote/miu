#pragma once
#include <cstddef>
#include <cstdint>

#if !defined(MIU_FORCE_FALLBACK_FDP) && defined(__has_include)
#  if __has_include(<fuzzer/FuzzedDataProvider.h>)
#    include <fuzzer/FuzzedDataProvider.h>
#    define MIU_HAS_SYSTEM_FDP 1
#  endif
#endif

#ifndef MIU_HAS_SYSTEM_FDP
#include <algorithm>
#include <array>
#include <cstring>
#include <initializer_list>
#include <limits>
#include <string>
#include <type_traits>
#include <vector>

// Minimal drop-in compatible FuzzedDataProvider for standalone corpus replay
// on compilers without LLVM's <fuzzer/FuzzedDataProvider.h> (e.g. GCC / MSVC).
class FuzzedDataProvider {
public:
    FuzzedDataProvider(const uint8_t* data, size_t size)
        : data_ptr_(data), num_bytes_(size) {}

    size_t remaining_bytes() const { return num_bytes_; }

    bool ConsumeBool() { return (ConsumeIntegral<uint8_t>() & 1u) != 0u; }

    template <typename T>
    T ConsumeIntegral() {
        return ConsumeIntegralInRange<T>(std::numeric_limits<T>::min(),
                                         std::numeric_limits<T>::max());
    }

    template <typename T>
    T ConsumeIntegralInRange(T min, T max) {
        static_assert(std::is_integral_v<T>, "Integral type required.");
        if (min > max) std::swap(min, max);
        using UnsignedT = std::make_unsigned_t<T>;
        UnsignedT range = static_cast<UnsignedT>(max) - static_cast<UnsignedT>(min);
        UnsignedT result = 0;
        size_t offset = 0;
        while (offset < sizeof(T) * 8 && (range >> offset) > 0 && num_bytes_ != 0) {
            --num_bytes_;
            result = (result << 8) | data_ptr_[num_bytes_];
            offset += 8;
        }
        if (range != std::numeric_limits<UnsignedT>::max()) {
            result = result % (range + 1);
        }
        return static_cast<T>(static_cast<UnsignedT>(min) + result);
    }

    std::string ConsumeBytesAsString(size_t num_bytes) {
        num_bytes = std::min(num_bytes, num_bytes_);
        std::string out(reinterpret_cast<const char*>(data_ptr_), num_bytes);
        Advance(num_bytes);
        return out;
    }

    std::string ConsumeRandomLengthString(size_t max_length) {
        std::string out;
        max_length = std::min(max_length, num_bytes_);
        out.reserve(std::min<size_t>(max_length, 256));
        for (size_t i = 0; i < max_length && num_bytes_ != 0; ++i) {
            char next = static_cast<char>(data_ptr_[0]);
            Advance(1);
            if (next == '\\' && num_bytes_ != 0) {
                next = static_cast<char>(data_ptr_[0]);
                Advance(1);
                if (next != '\\') break;
            }
            out.push_back(next);
        }
        return out;
    }

    std::string ConsumeRemainingBytesAsString() {
        return ConsumeBytesAsString(num_bytes_);
    }

    template <typename T, size_t N>
    T PickValueInArray(const T (&array)[N]) {
        return array[ConsumeIntegralInRange<size_t>(0, N - 1)];
    }

private:
    void Advance(size_t n) {
        if (n > num_bytes_) n = num_bytes_;
        data_ptr_ += n;
        num_bytes_ -= n;
    }

    const uint8_t* data_ptr_;
    size_t num_bytes_;
};
#endif
