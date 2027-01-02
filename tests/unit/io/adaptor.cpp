#include <jio/jio.hpp>

#include <array>
#include <cstddef>
#include <vector>

#include <catch2/catch_test_macros.hpp>

using namespace jio;

namespace
{
    std::vector<std::byte> bytes(std::size_t n, int first = 0)
    {
        std::vector<std::byte> v(n);
        for (std::size_t i = 0; i < n; ++i)
            v[i] = static_cast<std::byte>((first + static_cast<int>(i)) & 0xff);
        return v;
    }

    memory_device<> device_of(std::size_t n)
    {
        return memory_device<>(vector_buffer_represent{bytes(n), 0});
    }

    /// A stream: reads and moves forward only.
    class forward_only
    {
    public:
        explicit forward_only(std::size_t n) : m_device(device_of(n)) {}
        offset64_t offset(error_code_ptr ec = nullptr) const { return m_device.offset(ec); }
        offset64_t seek_forward(offset64_t off, error_code_ptr ec = nullptr)
        {
            return m_device.seek_forward(off, ec);
        }
        mutable_buffer read(mutable_buffer buf, error_code_ptr ec = nullptr)
        {
            return m_device.read(buf, ec);
        }

    private:
        memory_device<> m_device;
    };

    std::vector<std::byte> read_n(auto &device, std::size_t n)
    {
        std::vector<std::byte> out(n);
        out.resize(jio::read(device, out).size());
        return out;
    }
} // namespace

TEST_CASE("adaptors provide what the wrapped device provides", "[adaptor][concepts]")
{
    using vec = memory_device<>;
    static_assert(random_access<multiplex_device<vec>> && reader<multiplex_device<vec>> &&
                  writer<multiplex_device<vec>> && is_eofer<multiplex_device<vec>> &&
                  sizer<multiplex_device<vec>> && truncater<multiplex_device<vec>> &&
                  read_map<multiplex_device<vec>> && write_map<multiplex_device<vec>>);
    static_assert(forward_access<shift_device<vec>> && random_access<shift_device<vec>> &&
                  reader<shift_device<vec>> && writer<shift_device<vec>> &&
                  read_map<shift_device<vec>> && write_map<shift_device<vec>>);
    static_assert(random_access<sub_device<vec>> && reader<sub_device<vec>> &&
                  writer<sub_device<vec>> && is_eofer<sub_device<vec>> && sizer<sub_device<vec>> &&
                  truncater<sub_device<vec>> && read_map<sub_device<vec>> &&
                  write_map<sub_device<vec>>);

    using readonly = memory_device<const_buffer_represent>;
    static_assert(reader<multiplex_device<readonly>> && !writer<multiplex_device<readonly>> &&
                  !truncater<multiplex_device<readonly>> && !write_map<multiplex_device<readonly>>);
    static_assert(reader<shift_device<readonly>> && !writer<shift_device<readonly>> &&
                  !write_map<shift_device<readonly>>);
    static_assert(reader<sub_device<readonly>> && !writer<sub_device<readonly>> &&
                  !syncer<sub_device<readonly>> && !write_map<sub_device<readonly>>);

    // a device that cannot go back is still shifted, but the result cannot go back either
    static_assert(forward_access<shift_device<forward_only>> &&
                  !random_access<shift_device<forward_only>> && reader<shift_device<forward_only>>);
    static_assert(!random_access<forward_only>);
}

TEST_CASE("multiplex_device gives each user an own offset", "[adaptor][multiplex]")
{
    auto device = device_of(10);
    multiplex_device a(device);
    multiplex_device b(device, 5);

    CHECK(read_n(a, 3) == bytes(3, 0));
    CHECK(read_n(b, 3) == bytes(3, 5));
    CHECK(read_n(a, 3) == bytes(3, 3));
    CHECK(a.offset() == 6);
    CHECK(b.offset() == 8);

    CHECK(seek(a, 1) == 1);
    CHECK(read_n(a, 2) == bytes(2, 1));
    CHECK(read_n(b, 5) == bytes(2, 8)); // up to the end of the data
    CHECK(b.is_eof());
    CHECK(!a.is_eof());
    CHECK(a.size() == 10);
}

TEST_CASE("multiplex_device writes where its own offset is", "[adaptor][multiplex]")
{
    auto device = device_of(6);
    multiplex_device a(device);
    multiplex_device b(device, 4);

    const auto data = bytes(2, 100);
    CHECK(jio::write(a, data).empty());
    CHECK(jio::write(b, data).empty());
    CHECK(jio::write(a, data).empty());
    CHECK(a.offset() == 4);
    CHECK(b.offset() == 6);

    seek(a, 0);
    const std::vector<std::byte> expected{std::byte{100}, std::byte{101}, std::byte{100},
                                          std::byte{101}, std::byte{100}, std::byte{101}};
    CHECK(read_n(a, 10) == expected);

    CHECK(jio::truncate(a, 3) == 3);
    CHECK(a.size() == 3);
    jio::sync(a);
    CHECK(address(view_rd(a, {1, 3})).size() == 2);
}

TEST_CASE("shift_device hides the first bytes", "[adaptor][shift]")
{
    auto device = device_of(10);
    shift_device shifted(device, 4);

    CHECK(shifted.shift() == 4);
    CHECK(shifted.offset() == 0);
    CHECK(shifted.size() == 6);
    CHECK(read_n(shifted, 3) == bytes(3, 4)); // moved forward to the shift first
    CHECK(shifted.offset() == 3);
    CHECK(device.offset() == 7);

    CHECK(seek(shifted, 0) == 0);
    CHECK(device.offset() == 4);
    CHECK(read_n(shifted, 100) == bytes(6, 4));
    CHECK(shifted.is_eof());

    seek(shifted, 0);
    CHECK(seek_forward(shifted, 2) == 2);
    CHECK(read_n(shifted, 1) == bytes(1, 6));
}

TEST_CASE("shift_device skips the header of a stream", "[adaptor][shift]")
{
    forward_only stream(10);
    shift_device shifted(stream, 4);
    CHECK(shifted.offset() == 0);
    CHECK(read_n(shifted, 2) == bytes(2, 4));
    CHECK(shifted.offset() == 2);
    CHECK(seek_forward(shifted, 5) == 5);
    CHECK(read_n(shifted, 10) == bytes(1, 9));
}

TEST_CASE("shift_device is_eof looks at what is left behind the shift", "[adaptor][shift]")
{
    auto device = device_of(3);
    shift_device shifted(device, 5);
    CHECK(shifted.size() == 0);
    CHECK(shifted.is_eof()); // the device is behind the shift, and empty
    CHECK(read_n(shifted, 4).empty());
}

TEST_CASE("shift_device moves views, writes and truncation by the shift", "[adaptor][shift]")
{
    auto device = device_of(10);
    shift_device shifted(device, 4);

    CHECK(address(view_rd(shifted, {1, 3})).size() == 2);
    CHECK(address(view_rd(shifted, {1, 3})).data() == address(view_rd(device, {5, 7})).data());
    CHECK(address(view_rd(shifted, {2, unknown_offset})).size() == 4); // to the end of the data

    const auto data = bytes(2, 200);
    seek(shifted, 1);
    CHECK(jio::write(shifted, data).empty());
    CHECK(read_n(device, 0).empty());
    seek(device, 5);
    CHECK(read_n(device, 2) == data);

    CHECK(jio::truncate(shifted, 3) == 3);
    CHECK(device.size() == 7);
    CHECK(shifted.size() == 3);
}

TEST_CASE("shift_device reports what does not fit", "[adaptor][shift]")
{
    auto device = device_of(10);
    shift_device shifted(device, 4);
    const offset64_t far = unknown_offset - 2;
    const size64_t huge = std::numeric_limits<size64_t>::max() - 2;

    error_code ec;
    CHECK(seek(shifted, far, &ec) == 0);
    CHECK(ec == std::errc::value_too_large);
    CHECK_THROWS_AS(seek(shifted, far), io_error);
    CHECK(jio::truncate(shifted, huge, &ec) == 6); // the unchanged size, 10 less the shift
    CHECK(ec == std::errc::value_too_large);

    CHECK(address(view_rd(shifted, {far, unknown_offset}, &ec)).empty());
    CHECK(ec == std::errc::value_too_large);
    CHECK(address(view_wr(shifted, {0, far}, &ec)).empty());
    CHECK(ec == std::errc::value_too_large);

    // nothing changed
    CHECK(read_n(shifted, 2) == bytes(2, 4));
}

TEST_CASE("sub_device is a window with offsets from 0", "[adaptor][sub]")
{
    auto device = device_of(10);
    sub_device window(device, {2, 7});

    CHECK(window.section() == offset64_range{2, 7});
    CHECK(window.size() == 5);
    CHECK(window.offset() == 0);
    CHECK(read_n(window, 3) == bytes(3, 2));
    CHECK(window.offset() == 3);
    CHECK(read_n(window, 10) == bytes(2, 5)); // ends at the end of the window
    CHECK(window.is_eof());
    CHECK(read_n(window, 1).empty());

    CHECK(seek(window, 1) == 1);
    CHECK(!window.is_eof());
    CHECK(read_n(window, 1) == bytes(1, 3));

    // beyond the end: allowed, nothing to read
    CHECK(seek(window, 100) == 100);
    CHECK(window.offset() == 100);
    CHECK(window.is_eof());
    CHECK(read_n(window, 1).empty());
}

TEST_CASE("windows share a device and keep their own offsets", "[adaptor][sub]")
{
    auto device = device_of(10);
    sub_device first(device, {0, 4});
    sub_device second(device, {4, 10});

    CHECK(read_n(second, 2) == bytes(2, 4));
    CHECK(read_n(first, 2) == bytes(2, 0));
    CHECK(read_n(second, 2) == bytes(2, 6));
    CHECK(first.offset() == 2);
    CHECK(second.offset() == 4);
}

TEST_CASE("a write to a window stops at its end", "[adaptor][sub]")
{
    auto device = device_of(10);
    sub_device window(device, {2, 5});

    const auto data = bytes(5, 100);
    seek(window, 1);
    error_code ec;
    const const_buffer rest = jio::write(window, data, &ec);
    CHECK(ec == std::errc::no_space_on_device);
    CHECK(rest.size() == 3); // two bytes fit
    CHECK(rest.data() == data.data() + 2);
    CHECK(window.offset() == 3);

    seek(device, 2);
    const std::vector<std::byte> expected{std::byte{2}, std::byte{100}, std::byte{101},
                                          std::byte{5}};
    CHECK(read_n(device, 4) == expected);

    // at the end nothing fits; writing nothing is fine
    CHECK(jio::write(window, data, &ec).size() == 5);
    CHECK(ec == std::errc::no_space_on_device);
    CHECK_THROWS_AS(jio::write(window, data), io_error);
    CHECK(jio::write(window, const_buffer{}, &ec).empty());
    CHECK(!ec);
}

TEST_CASE("views of a window are relative to it", "[adaptor][sub]")
{
    auto device = device_of(10);
    sub_device window(device, {2, 7});

    CHECK(address(view_rd(window, {1, 3})).data() == address(view_rd(device, {3, 5})).data());
    CHECK(address(view_rd(window, {1, unknown_offset})).size() == 4);
    CHECK(address(view_wr(window, {0, 5})).size() == 5);
    CHECK(address(view_rd(window, {5, 5})).empty());

    error_code ec;
    CHECK(address(view_rd(window, {0, 6}, &ec)).empty());
    CHECK(ec == std::errc::invalid_argument);
    CHECK(address(view_wr(window, {6, unknown_offset}, &ec)).empty());
    CHECK(ec == std::errc::invalid_argument);
    CHECK_THROWS_AS(view_rd(window, {0, 6}), io_error);
}

TEST_CASE("a window cannot be resized", "[adaptor][sub]")
{
    auto device = device_of(10);
    sub_device window(device, {2, 7});

    CHECK(jio::truncate(window, 5) == 5);
    error_code ec;
    CHECK(jio::truncate(window, 4, &ec) == 5);
    CHECK(ec == std::errc::invalid_argument);
    CHECK_THROWS_AS(jio::truncate(window, 6), io_error);
    jio::sync(window);
    CHECK(device.size() == 10);
}

TEST_CASE("a failed truncate of a window changes nothing", "[adaptor][sub]")
{
    auto device = device_of(10);
    sub_device window(device, {2, 7});
    seek(window, 3);
    const auto view = view_rd(window, {0, 5});

    error_code ec;
    for (const size64_t wanted : {size64_t{0}, size64_t{4}, size64_t{6}, size64_t{100}})
    {
        CHECK(jio::truncate(window, wanted, &ec) == 5);
        CHECK(ec == std::errc::invalid_argument);
    }

    CHECK(window.size() == 5);
    CHECK(offset(window) == 3);
    CHECK(device.size() == 10);
    CHECK(std::vector<std::byte>(address(view).begin(), address(view).end()) == bytes(5, 2));
    CHECK(read_n(device, 10) == bytes(10));
}

TEST_CASE("a window over a shorter device reads less", "[adaptor][sub]")
{
    auto device = device_of(4);
    sub_device window(device, {2, 8});
    CHECK(window.size() == 6);
    CHECK(read_n(window, 10) == bytes(2, 2));
}

namespace
{
    /// Reads, and has nothing else: no offset, no way forward.
    class stream_source
    {
    public:
        explicit stream_source(std::size_t n) : m_device(device_of(n)) {}
        mutable_buffer read(mutable_buffer buf, error_code_ptr ec = nullptr)
        {
            return m_device.read(buf, ec);
        }

    private:
        memory_device<> m_device;
    };

    /// Writes, and has nothing else.
    class sink_only
    {
    public:
        const_buffer write(const_buffer buf, error_code_ptr = nullptr)
        {
            data.insert(data.end(), buf.begin(), buf.end());
            return buf.last(0);
        }
        std::vector<std::byte> data;
    };
} // namespace

TEST_CASE("a window writes what the device takes, and does not call that the end of the window",
          "[adaptor][sub]")
{
    bad_device device(bad::at_most(3), bytes(20));
    sub_device window(device, {0, 10});
    const auto data = bytes(8, 100);
    error_code ec;
    const const_buffer rest = jio::write(window, data, &ec);
    CHECK(!ec);
    CHECK(rest.size() == 5);
    CHECK(window.offset() == 3);

    // all of it, the window being long enough; then more than it holds
    CHECK(write_all(window, rest, &ec).empty());
    CHECK(!ec);
    CHECK(window.offset() == 8);
    CHECK(write_all(window, bytes(5, 200), &ec).size() == 3);
    CHECK(ec == std::errc::no_space_on_device);
    CHECK(window.offset() == 10);
}

TEST_CASE("a window is at its end where a shorter device ends", "[adaptor][sub]")
{
    auto device = device_of(5);
    sub_device window(device, {0, 10});
    CHECK(!window.is_eof());
    CHECK(read_n(window, 5).size() == 5);
    CHECK(window.is_eof());
    CHECK(read_n(window, 5).empty());

    sub_device behind(device, {8, 12}); // starts where the device has ended
    CHECK(behind.is_eof());
}

TEST_CASE("counting gives the offset and the way forward to a stream", "[adaptor][counting]")
{
    static_assert(!sequence<stream_source>);
    static_assert(
        sequence<counting_device<stream_source>> &&
        forward_access<counting_device<stream_source>> && reader<counting_device<stream_source>> &&
        !writer<counting_device<stream_source>> && !random_access<counting_device<stream_source>>);

    stream_source stream(20);
    counting_device counted(stream);
    CHECK(counted.offset() == 0);
    CHECK(read_n(counted, 3) == bytes(3));
    CHECK(counted.offset() == 3);
    CHECK(seek_forward(counted, 10) == 10);
    CHECK(read_n(counted, 2) == bytes(2, 10));
    CHECK(counted.offset() == 12);

    // to the end, and beyond: the data ends
    CHECK(seek_forward(counted, 100) == 20);
    CHECK(counted.offset() == 20);
}

TEST_CASE("a shifted stream hides its header", "[adaptor][counting]")
{
    stream_source stream(20);
    counting_device counted(stream);
    shift_device shifted(counted, 4);
    CHECK(read_n(shifted, 3) == bytes(3, 4));
    CHECK(shifted.offset() == 3);
}

TEST_CASE("counting counts what is written too", "[adaptor][counting]")
{
    sink_only sink;
    counting_device counted(sink, 100);
    CHECK(jio::write(counted, bytes(5)).empty());
    CHECK(counted.offset() == 105);
    CHECK(sink.data == bytes(5));
    static_assert(writer<counting_device<sink_only>> && sequence<counting_device<sink_only>> &&
                  !forward_access<counting_device<sink_only>>);
}

TEST_CASE("a limited reader reads so much and then the data ends", "[adaptor][limit]")
{
    auto device = device_of(10);
    limit_reader limited(device, 4);
    CHECK(limited.remaining() == 4);
    CHECK(!limited.is_eof());
    CHECK(read_n(limited, 8) == bytes(4));
    CHECK(limited.remaining() == 0);
    CHECK(limited.is_eof());
    CHECK(read_n(limited, 8).empty());
    CHECK(device.offset() == 4); // the rest of the device is untouched

    auto short_device = device_of(3);
    limit_reader more(short_device, 100);
    CHECK(read_n(more, 8) == bytes(3));
    CHECK(more.is_eof());
    CHECK(more.remaining() == 97);

    limit_reader none(device, 0);
    CHECK(read_n(none, 1).empty());
}

TEST_CASE("a limited writer writes so much and then reports that it is full", "[adaptor][limit]")
{
    auto device = device_of(0);
    limit_writer limited(device, 4);
    error_code ec;
    CHECK(jio::write(limited, bytes(3), &ec).empty());
    CHECK(!ec);
    const auto rest = jio::write(limited, bytes(3, 10), &ec);
    CHECK(ec == std::errc::no_space_on_device);
    CHECK(rest.size() == 2);
    CHECK(limited.remaining() == 0);
    CHECK(device.size() == 4);
    CHECK(jio::write(limited, bytes(1), &ec).size() == 1);
    CHECK(ec == std::errc::no_space_on_device);
    CHECK(jio::write(limited, const_buffer{}, &ec).empty());
    CHECK(!ec);
}

TEST_CASE("stream_only hides the views and keeps the rest", "[adaptor][stream_only]")
{
    using wrapped = stream_only<memory_device<>>;
    static_assert(read_map<memory_device<>> && write_map<memory_device<>>);
    static_assert(!read_map<wrapped> && !write_map<wrapped>);
    static_assert(reader<wrapped> && writer<wrapped> && random_access<wrapped> &&
                  forward_access<wrapped> && sizer<wrapped> && is_eofer<wrapped> &&
                  truncater<wrapped> && closable<wrapped>);
    static_assert(!random_access<stream_only<stream_source>>);

    auto device = device_of(10);
    wrapped stream(device);
    CHECK(read_n(stream, 4) == bytes(4));
    CHECK(stream.offset() == 4);
    CHECK(stream.seek(8) == 8);
    CHECK(stream.size() == 10);
    CHECK(!stream.is_eof());
}

TEST_CASE("counting passes a truncation, and a limit shows the offset",
          "[adaptor][counting][limit]")
{
    auto device = device_of(10);
    counting_device counted(device);
    CHECK(read_n(counted, 3).size() == 3);
    CHECK(counted.truncate(5) == 5);
    CHECK(device.size() == 5);
    CHECK(counted.offset() == 3);

    limit_reader limited(device, 2);
    CHECK(limited.offset() == 3); // where the device is
    CHECK(read_n(limited, 5).size() == 2);
    CHECK(limited.offset() == 5);
    static_assert(sequence<limit_reader<memory_device<>>> &&
                  !random_access<limit_reader<memory_device<>>>);

    limit_writer writing(device, 4);
    CHECK(writing.offset() == 5);
}
