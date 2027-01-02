#include <jio/std/saturating.hpp>

#include <cstdint>
#include <limits>

#include <catch2/catch_test_macros.hpp>

using namespace jio;

namespace
{
    // every pair of the type, against the same operation in a type that holds the result
    template <typename T> void check_all()
    {
        constexpr int low = std::numeric_limits<T>::min();
        constexpr int high = std::numeric_limits<T>::max();
        const auto clamp = [](int v)
        {
            return static_cast<T>(v < low ? low : v > high ? high : v);
        };
        for (int a = low; a <= high; ++a)
        {
            for (int b = low; b <= high; ++b)
            {
                const auto x = static_cast<T>(a);
                const auto y = static_cast<T>(b);
                CHECK(saturating_add(x, y) == clamp(a + b));
                CHECK(saturating_sub(x, y) == clamp(a - b));
                CHECK(saturating_mul(x, y) == clamp(a * b));
                if (b != 0)
                    CHECK(saturating_div(x, y) == clamp(a / b));
            }
        }
    }
} // namespace

TEST_CASE("the saturating operations agree with a wider type for every pair of the small types",
          "[saturating]")
{
    check_all<std::int8_t>();
    check_all<std::uint8_t>();
}

TEST_CASE("the saturating operations at the limits of the large types", "[saturating]")
{
    constexpr auto imax = std::numeric_limits<std::int64_t>::max();
    constexpr auto imin = std::numeric_limits<std::int64_t>::min();
    constexpr auto umax = std::numeric_limits<std::uint64_t>::max();

    static_assert(saturating_add(imax, std::int64_t{1}) == imax);
    static_assert(saturating_add(imin, std::int64_t{-1}) == imin);
    static_assert(saturating_sub(imin, std::int64_t{1}) == imin);
    static_assert(saturating_sub(imax, std::int64_t{-1}) == imax);
    static_assert(saturating_mul(imax, std::int64_t{2}) == imax);
    static_assert(saturating_mul(imin, std::int64_t{2}) == imin);
    static_assert(saturating_mul(imin, std::int64_t{-1}) == imax);
    static_assert(saturating_div(imin, std::int64_t{-1}) == imax);
    static_assert(saturating_add(umax, std::uint64_t{1}) == umax);
    static_assert(saturating_sub(std::uint64_t{1}, std::uint64_t{2}) == 0);
    static_assert(saturating_mul(umax, umax) == umax);
}

TEST_CASE("saturating_cast clamps to the range of the target", "[saturating]")
{
    static_assert(saturating_cast<std::int8_t>(300) == 127);
    static_assert(saturating_cast<std::int8_t>(-300) == -128);
    static_assert(saturating_cast<std::uint8_t>(-1) == 0);
    static_assert(saturating_cast<std::uint8_t>(255) == 255);
    static_assert(saturating_cast<std::int64_t>(std::uint64_t{1} << 63) ==
                  std::numeric_limits<std::int64_t>::max());
    static_assert(saturating_cast<std::uint64_t>(std::int64_t{-5}) == 0);
    static_assert(saturating_cast<int>(42u) == 42);
}
