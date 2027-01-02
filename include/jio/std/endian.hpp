#pragma once

// What C++23 <bit> (std::endian, std::byteswap) lacks for reading and writing binary data: the
// conversion of a value between byte orders, and the load and store of a value in a byte order from
// and to bytes. The byte orders are std::endian::little and std::endian::big.
//
// The types are the arithmetic and enumeration types of 1, 2, 4 or 8 bytes. The conversion of a
// floating point value swaps its bytes, so it is not a number while it is in the other order.

#include <jio/std/contract.hpp>

#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <type_traits>

namespace jio
{
    namespace detail
    {
        template <std::size_t N> struct endian_word;
        template <> struct endian_word<1>
        {
            using type = std::uint8_t;
        };
        template <> struct endian_word<2>
        {
            using type = std::uint16_t;
        };
        template <> struct endian_word<4>
        {
            using type = std::uint32_t;
        };
        template <> struct endian_word<8>
        {
            using type = std::uint64_t;
        };
    } // namespace detail

    /// A type whose byte order is that of its object representation: arithmetic and enumeration
    /// types of 1, 2, 4 or 8 bytes.
    template <typename T>
    concept endian_type = (std::is_arithmetic_v<T> || std::is_enum_v<T>) &&
                          (sizeof(T) == 1 || sizeof(T) == 2 || sizeof(T) == 4 || sizeof(T) == 8);

    template <std::endian E>
    concept byte_order = E == std::endian::little || E == std::endian::big;

    /// @return value, which is in the byte order From, in the byte order To
    template <std::endian From, std::endian To, endian_type T>
        requires byte_order<From> && byte_order<To>
    [[nodiscard]] constexpr T convert_endian(T value) noexcept
    {
        if constexpr (From == To || sizeof(T) == 1)
            return value;
        else
        {
            using word = typename detail::endian_word<sizeof(T)>::type;
            return std::bit_cast<T>(std::byteswap(std::bit_cast<word>(value)));
        }
    }

    /// @return value, of this machine, in the byte order E
    template <std::endian E, endian_type T> [[nodiscard]] constexpr T to_endian(T value) noexcept
    {
        return convert_endian<std::endian::native, E>(value);
    }

    /// @return value, which is in the byte order E, in that of this machine
    template <std::endian E, endian_type T> [[nodiscard]] constexpr T from_endian(T value) noexcept
    {
        return convert_endian<E, std::endian::native>(value);
    }

    /// @return the value of type T that the bytes hold in the byte order E
    /// @pre bytes.size() == sizeof(T)
    template <std::endian E, endian_type T>
    [[nodiscard]] T load_endian(std::span<const std::byte> bytes) noexcept
    {
        JIO_Expects(bytes.size() == sizeof(T));
        T value;
        std::memcpy(&value, bytes.data(), sizeof(T));
        return from_endian<E>(value);
    }

    /// Writes value to the bytes, in the byte order E.
    /// @pre bytes.size() == sizeof(T)
    template <std::endian E, endian_type T>
    void store_endian(std::span<std::byte> bytes, T value) noexcept
    {
        JIO_Expects(bytes.size() == sizeof(T));
        const T converted = to_endian<E>(value);
        std::memcpy(bytes.data(), &converted, sizeof(T));
    }
} // namespace jio
