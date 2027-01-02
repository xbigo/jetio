#include <jio/std/endian.hpp>

#include <array>
#include <cstdint>

#include <catch2/catch_test_macros.hpp>

using namespace jio;

namespace
{
    constexpr auto little = std::endian::little;
    constexpr auto big = std::endian::big;

    enum class color : std::uint16_t
    {
        red = 0x0102
    };
} // namespace

static_assert(endian_type<int> && endian_type<double> && endian_type<color>);
static_assert(!endian_type<long double> && !endian_type<void *>);

TEST_CASE("convert_endian swaps only when the orders differ", "[endian]")
{
    STATIC_REQUIRE(convert_endian<little, big>(std::uint16_t{0x0102}) == 0x0201);
    STATIC_REQUIRE(convert_endian<big, little>(std::uint32_t{0x01020304}) == 0x04030201u);
    STATIC_REQUIRE(convert_endian<little, little>(std::uint32_t{0x01020304}) == 0x01020304u);
    STATIC_REQUIRE(convert_endian<little, big>(std::uint8_t{7}) == 7);
    STATIC_REQUIRE(convert_endian<little, big>(std::int64_t{0x0102030405060708}) ==
                   0x0807060504030201);
    STATIC_REQUIRE(convert_endian<little, big>(color::red) == static_cast<color>(0x0201));
}

TEST_CASE("convert_endian twice is the identity, for floating point too", "[endian]")
{
    for (double d : {0.0, 1.5, -3.25e100})
        CHECK(convert_endian<big, little>(convert_endian<little, big>(d)) == d);
    CHECK(convert_endian<big, little>(convert_endian<little, big>(2.5f)) == 2.5f);
}

TEST_CASE("to_endian and from_endian use the native order", "[endian]")
{
    constexpr std::uint32_t v = 0x01020304;
    STATIC_REQUIRE(to_endian<std::endian::native>(v) == v);
    STATIC_REQUIRE(from_endian<big>(to_endian<big>(v)) == v);
    STATIC_REQUIRE(from_endian<little>(to_endian<little>(v)) == v);
}

TEST_CASE("store_endian and load_endian", "[endian]")
{
    std::array<std::byte, 4> b{};
    store_endian<big>(b, std::uint32_t{0x01020304});
    CHECK(b == std::array<std::byte, 4>{std::byte{1}, std::byte{2}, std::byte{3}, std::byte{4}});
    CHECK(load_endian<big, std::uint32_t>(b) == 0x01020304u);
    CHECK(load_endian<little, std::uint32_t>(b) == 0x04030201u);

    store_endian<little>(b, std::int32_t{-2});
    CHECK(load_endian<little, std::int32_t>(b) == -2);

    std::array<std::byte, 8> d{};
    store_endian<little>(d, 1.25);
    CHECK(load_endian<little, double>(d) == 1.25);
}
