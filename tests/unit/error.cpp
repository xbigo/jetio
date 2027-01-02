#include <jio/error.hpp>
#include <jio/io/memory.hpp>

#include <expected>
#include <new>
#include <ranges>
#include <source_location>
#include <string>
#include <string_view>
#include <vector>

#include <catch2/catch_test_macros.hpp>

using namespace jio;

TEST_CASE("errors are reported through the error code", "[error]")
{
    error_code ec;
    set_error_or_throw(&ec, std::errc::invalid_argument);
    CHECK(ec == std::errc::invalid_argument);
    CHECK(has_error(&ec));

    clear_error(&ec);
    CHECK(!ec);
    CHECK(!has_error(&ec));
}

TEST_CASE("errors are thrown without an error code", "[error]")
{
    try
    {
        set_error_or_throw(nullptr, std::errc::value_too_large);
        FAIL("no exception");
    }
    catch (const io_error &e)
    {
        CHECK(e.code() == std::errc::value_too_large);
    }
}

TEST_CASE("a null error code is accepted everywhere", "[error]")
{
    clear_error(nullptr);
    CHECK(!has_error(nullptr));
    static_assert(noexcept(clear_error(nullptr)));
    static_assert(noexcept(has_error(nullptr)));
}

namespace
{
    struct bad_input : exception
    {
        using exception::exception;
    };
} // namespace

TEST_CASE("a failure can be thrown as a type of its own, with the place it was reported", "[error]")
{
    const auto here = std::source_location::current();
    try
    {
        set_error_or_throw<bad_input>(nullptr, std::errc::invalid_argument, "the input");
        FAIL("no exception");
    }
    catch (const bad_input &e)
    {
        CHECK(e.code() == std::errc::invalid_argument);
        CHECK(std::string(e.what()).starts_with("the input"));
        CHECK(std::string_view(e.where().file_name()) == here.file_name());
        CHECK(e.where().line() == here.line() + 3);
    }

    error_code ec;
    set_error_or_throw<bad_input>(&ec, std::errc::invalid_argument); // no exception with a code
    CHECK(ec == std::errc::invalid_argument);
}

TEST_CASE("io_error is one of the exceptions of the library", "[error]")
{
    static_assert(std::is_base_of_v<exception, io_error>);
    static_assert(std::is_base_of_v<std::system_error, exception>);
}

namespace
{
    int halve(int n, error_code_ptr ec)
    {
        if (n % 2 != 0)
        {
            set_error_or_throw(ec, std::errc::invalid_argument);
            return 0;
        }
        clear_error(ec);
        return n / 2;
    }

    void check_even(int n, error_code_ptr ec)
    {
        if (n % 2 != 0)
            set_error_or_throw(ec, std::errc::invalid_argument);
        else
            clear_error(ec);
    }
} // namespace

TEST_CASE("attempt gives the result, or the error", "[error]")
{
    const auto four = attempt(halve, 8);
    static_assert(std::is_same_v<decltype(four), const std::expected<int, error_code>>);
    REQUIRE(four);
    CHECK(*four == 4);

    const auto odd = attempt(halve, 7);
    REQUIRE(!odd);
    CHECK(odd.error() == std::errc::invalid_argument);

    CHECK(attempt(check_even, 2).has_value());
    CHECK(attempt(check_even, 3).error() == std::errc::invalid_argument);
}

TEST_CASE("attempt composes with the operations of expected", "[error]")
{
    const auto quarter = attempt(halve, 8).and_then([](int n) { return attempt(halve, n); });
    CHECK(quarter.value() == 2);

    const auto odd_half = attempt(halve, 6).and_then([](int n) { return attempt(halve, n); });
    CHECK(odd_half.error() == std::errc::invalid_argument);

    const auto recovered =
        attempt(halve, 5).or_else([](error_code) -> std::expected<int, error_code> { return -1; });
    CHECK(recovered.value() == -1);
}

TEST_CASE("attempt calls the operations of a device", "[error]")
{
    memory_device<> device(vector_buffer_represent{{std::byte{1}, std::byte{2}, std::byte{3}}, 0});
    CHECK(attempt(&memory_device<>::size, device).value() == 3);

    std::byte storage[2];
    const auto got = attempt(jio::read, device, mutable_buffer(storage));
    REQUIRE(got);
    CHECK(got->size() == 2);
    CHECK(attempt(jio::seek, device, offset64_t{1}).value() == 1);
}

TEST_CASE("an exception is not an error code: attempt lets it through", "[error]")
{
    const auto throws = [](error_code_ptr) -> int { throw std::bad_alloc(); };
    CHECK_THROWS_AS(attempt(throws), std::bad_alloc);
}

TEST_CASE("first_error, then and report chain the results of a range", "[error]")
{
    const auto check_all = [](const std::vector<int> &inputs, int &made)
    {
        return first_error(inputs | std::views::transform(
                                        [&](int n)
                                        {
                                            ++made;
                                            return attempt(check_even, n);
                                        }));
    };
    int made = 0;
    CHECK(check_all({2, 4, 6}, made).has_value());
    CHECK(made == 3);
    made = 0;
    CHECK(check_all({2, 3, 5}, made).error() == std::errc::invalid_argument);
    CHECK(made == 2); // nothing after the first error is made
    CHECK(check_all({}, made).has_value());

    // then continues each result that has a value
    const std::vector<int> inputs{2, 4};
    const auto chained = inputs |
                         std::views::transform([](int n) { return attempt(check_even, n); }) |
                         std::views::transform(then([] { return attempt(check_even, 3); }));
    CHECK(first_error(chained).error() == std::errc::invalid_argument);

    error_code ec = std::make_error_code(std::errc::io_error);
    report(std::expected<void, error_code>{}, &ec);
    CHECK(!ec);
    report(std::unexpected(std::make_error_code(std::errc::invalid_argument)), &ec);
    CHECK(ec == std::errc::invalid_argument);
    CHECK_THROWS_AS(report(std::unexpected(std::make_error_code(std::errc::io_error)), nullptr),
                    io_error);
}
