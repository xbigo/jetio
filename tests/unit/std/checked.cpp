#include <jio/std/checked.hpp>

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
        const auto fits = [](int v) { return v >= low && v <= high; };
        const auto agrees = [&](auto result, int wide)
        {
            if (!fits(wide))
                return !result && result.error() == std::errc::value_too_large;
            return result && *result == static_cast<T>(wide);
        };
        for (int a = low; a <= high; ++a)
        {
            for (int b = low; b <= high; ++b)
            {
                const auto x = static_cast<T>(a);
                const auto y = static_cast<T>(b);
                CHECK(agrees(checked_add(x, y), a + b));
                CHECK(agrees(checked_sub(x, y), a - b));
                CHECK(agrees(checked_mul(x, y), a * b));
            }
        }
    }
} // namespace

TEST_CASE("the checked operations agree with a wider type for every pair of the small types",
          "[checked]")
{
    check_all<std::int8_t>();
    check_all<std::uint8_t>();
}

TEST_CASE("the checked operations at the limits of the large types", "[checked]")
{
    constexpr auto imax = std::numeric_limits<std::int64_t>::max();
    constexpr auto imin = std::numeric_limits<std::int64_t>::min();
    constexpr auto umax = std::numeric_limits<std::uint64_t>::max();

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

TEST_CASE("the integer types are not bool and not the characters", "[checked]")
{
    static_assert(integer_type<int> && integer_type<unsigned long> && !integer_type<bool> &&
                  !integer_type<char> && !integer_type<char8_t> && !integer_type<wchar_t>);
}
