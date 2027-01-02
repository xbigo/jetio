#include <jio/std/arithmetic.hpp>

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
                const auto fits = [](int v) { return v >= low && v <= high; };
                const auto agrees = [&](auto result, int wide)
                {
                    if (!fits(wide))
                        return !result && result.error() == std::errc::value_too_large;
                    return result && *result == static_cast<T>(wide);
                };

                CHECK(agrees(checked_add(x, y), a + b));
                CHECK(agrees(checked_sub(x, y), a - b));
                CHECK(agrees(checked_mul(x, y), a * b));

                CHECK(saturating_add(x, y) == clamp(a + b));
                CHECK(saturating_sub(x, y) == clamp(a - b));
                CHECK(saturating_mul(x, y) == clamp(a * b));
                if (b != 0)
                    CHECK(saturating_div(x, y) == clamp(a / b));
            }
        }
    }
} // namespace

TEST_CASE("the operations agree with a wider type for every pair of the small types",
          "[arithmetic]")
{
    check_all<std::int8_t>();
    check_all<std::uint8_t>();
}

TEST_CASE("the operations at the limits of the large types", "[arithmetic]")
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

    CHECK(checked_add(imax - 1, std::int64_t{1}) == imax);
    CHECK(!checked_add(imax, std::int64_t{1}));
    CHECK(!checked_sub(imin, std::int64_t{1}));
    CHECK(!checked_mul(imin, std::int64_t{-1}));
    CHECK(!checked_sub(std::uint64_t{0}, std::uint64_t{1}));
    CHECK(!checked_mul(umax, std::uint64_t{2}));
    CHECK(checked_mul(std::uint64_t{1} << 32, std::uint64_t{1} << 31) == std::uint64_t{1} << 63);

    // the results chain
    const auto sum =
        checked_add(std::uint64_t{1}, std::uint64_t{2})
            .and_then([](std::uint64_t s) { return checked_mul(s, std::uint64_t{3}); });
    CHECK(sum == 9);
    CHECK(!checked_add(umax, std::uint64_t{1})
               .and_then([](std::uint64_t s) { return checked_mul(s, std::uint64_t{3}); }));
}

TEST_CASE("saturating_cast clamps to the range of the target", "[arithmetic]")
{
    static_assert(saturating_cast<std::int8_t>(300) == 127);
    static_assert(saturating_cast<std::int8_t>(-300) == -128);
    static_assert(saturating_cast<std::uint8_t>(-1) == 0);
    static_assert(saturating_cast<std::uint8_t>(255) == 255);
    static_assert(saturating_cast<std::int64_t>(std::uint64_t{1} << 63) ==
                  std::numeric_limits<std::int64_t>::max());
    static_assert(saturating_cast<std::uint64_t>(std::int64_t{-5}) == 0);
    static_assert(saturating_cast<int>(42u) == 42);

    static_assert(integer_type<int> && integer_type<unsigned long> && !integer_type<bool> &&
                  !integer_type<char> && !integer_type<char8_t> && !integer_type<wchar_t>);
}
