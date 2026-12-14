// Errors as values: the operations of a device, composed with std::expected.
//
// Every operation of a device takes a trailing error_code_ptr. Without one a failure is thrown
// as jio::io_error; with one it is stored there. attempt() turns the second form into a
// std::expected, which has and_then, transform and or_else, so a chain of operations stops at the
// first failure, and the error is dealt with once, at the end.
//
// The device is a memory device over 8 bytes, which is full after a few writes.

#include <jio/jio.hpp>

#include <array>
#include <iostream>
#include <span>
#include <string_view>

using namespace jio;

namespace
{
    const_buffer bytes_of(std::string_view text) { return std::as_bytes(std::span(text)); }

    // A record is the length in one byte, then the text. The result is the offset after it.
    template <writer Device>
    std::expected<offset64_t, error_code> store(Device &device, std::string_view text)
    {
        const std::byte length{static_cast<unsigned char>(text.size())};
        return attempt(jio::write, device, const_buffer(&length, 1))
            .and_then([&](const_buffer) { return attempt(jio::write, device, bytes_of(text)); })
            .and_then([&](const_buffer) { return attempt(jio::offset, device); });
    }
} // namespace

int main()
{
    std::array<std::byte, 8> storage{};
    mutable_buffer buffer(storage);
    std::size_t pos = 0;
    memory_device<mutable_buffer_represent> device(mutable_buffer_represent{buffer, pos});

    // 1. Without an error code a failure is an exception.
    try
    {
        jio::write(device, bytes_of("abc"));
        std::cout << "written, now at " << jio::offset(device) << '\n';
    }
    catch (const io_error &e)
    {
        std::cout << "failed: " << e.code().message() << '\n';
    }

    // 2. With an error code the failure is a value to look at, after each call.
    error_code ec;
    jio::write(device, bytes_of("de"), &ec);
    if (ec)
        std::cout << "failed: " << ec.message() << '\n';
    else
        std::cout << "written, now at " << jio::offset(device) << '\n';

    // 3. As a std::expected: the operations are chained, and the error is met once.
    const auto first = store(device, "");
    std::cout << "an empty record: " << (first ? "stored" : first.error().message()) << '\n';

    const auto second = store(device, "xyz"); // does not fit, the chain stops in the write
    std::cout << "a record of three: " << (second ? "stored" : second.error().message()) << '\n';

    // or_else gives a value instead of the error, transform changes the value
    const auto left = store(device, "xyz")
                          .or_else([&](error_code) -> std::expected<offset64_t, error_code>
                                   { return offset64_t{8}; })
                          .transform([](offset64_t at) { return 8 - at; });
    std::cout << "bytes left: " << left.value() << '\n';

    return (first && !second) ? 0 : 1;
}
