#include <jio/std/bitmask.hpp>

#include <catch2/catch_test_macros.hpp>

using namespace jio;

namespace
{
    enum class bits : unsigned char
    {
        none = 0,
        a = 1,
        b = 2,
        c = 4
    };

    enum class plain : unsigned
    {
        x = 1,
        y = 2
    };
} // namespace

template <> inline constexpr bool jio::enable_bitmask<bits> = true;

static_assert(bitmask_enum<bits>);
static_assert(!bitmask_enum<plain>);
static_assert(!bitmask_enum<int>);

TEST_CASE("bitmask operators", "[std][bitmask]")
{
    STATIC_REQUIRE((bits::a | bits::b) == static_cast<bits>(3));
    STATIC_REQUIRE((bits::a & bits::b) == bits::none);
    STATIC_REQUIRE((bits::a ^ bits::a) == bits::none);
    STATIC_REQUIRE((~bits::a & (bits::a | bits::c)) == bits::c);

    auto v = bits::a;
    v |= bits::c;
    REQUIRE(v == static_cast<bits>(5));
    v &= bits::c;
    REQUIRE(v == bits::c);
    v ^= bits::c;
    REQUIRE(v == bits::none);
}

TEST_CASE("bitmask has_flag", "[std][bitmask]")
{
    constexpr auto set = bits::a | bits::c;
    STATIC_REQUIRE(has_flag(set, bits::a));
    STATIC_REQUIRE(!has_flag(set, bits::b));
    STATIC_REQUIRE(has_flag(set, bits::b | bits::c));
    STATIC_REQUIRE(!has_flag(bits::none, bits::a));
}
