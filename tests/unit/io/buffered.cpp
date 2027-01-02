#include <jio/jio.hpp>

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

    /// A memory device that counts the calls it gets.
    struct traced
    {
        explicit traced(std::vector<std::byte> data = {})
            : inner(vector_buffer_represent{std::move(data), 0})
        {
        }

        mutable_buffer read(mutable_buffer buf, error_code_ptr ec = nullptr)
        {
            ++reads;
            return inner.read(buf, ec);
        }
        const_buffer write(const_buffer buf, error_code_ptr ec = nullptr)
        {
            ++writes;
            return inner.write(buf, ec);
        }
        offset64_t offset(error_code_ptr ec = nullptr) const { return inner.offset(ec); }
        offset64_t seek(offset64_t off, error_code_ptr ec = nullptr)
        {
            ++seeks;
            return inner.seek(off, ec);
        }
        size64_t size(error_code_ptr ec = nullptr) const { return inner.size(ec); }
        void sync(error_code_ptr ec = nullptr)
        {
            ++syncs;
            inner.sync(ec);
        }
        const std::vector<std::byte> &data() const { return inner.underlying().data; }

        memory_device<> inner;
        int reads = 0;
        int writes = 0;
        int seeks = 0;
        int syncs = 0;
    };

    const std::vector<std::byte> &data_of(const memory_device<> &device)
    {
        return device.underlying().data;
    }

    std::vector<std::byte> take(auto &device, std::size_t n)
    {
        std::vector<std::byte> out(n);
        out.resize(jio::read(device, out).size());
        return out;
    }
} // namespace

TEST_CASE("buffered adaptors provide what the wrapped device provides", "[buffered][concepts]")
{
    static_assert(reader<buffered_reader<traced>> && is_eofer<buffered_reader<traced>> &&
                  sequence<buffered_reader<traced>> && random_access<buffered_reader<traced>> &&
                  forward_access<buffered_reader<traced>> && sizer<buffered_reader<traced>> &&
                  !writer<buffered_reader<traced>>);
    static_assert(writer<buffered_writer<traced>> && syncer<buffered_writer<traced>> &&
                  sequence<buffered_writer<traced>> && random_access<buffered_writer<traced>> &&
                  !reader<buffered_writer<traced>>);
    static_assert(!std::is_move_constructible_v<buffered_reader<traced>> &&
                  !std::is_move_constructible_v<buffered_writer<traced>>);
}

TEST_CASE("small reads are served from the buffer", "[buffered][reader]")
{
    traced device(bytes(100));
    buffered_reader reader(device, 32);
    std::vector<std::byte> all;
    for (int i = 0; i < 100; ++i)
    {
        const auto one = take(reader, 1);
        REQUIRE(one.size() == 1);
        all.push_back(one[0]);
    }
    CHECK(all == bytes(100));
    CHECK(device.reads == 4); // 32, 32, 32, 4
    CHECK(reader.is_eof());
    CHECK(take(reader, 1).empty());
}

TEST_CASE("a read as large as the buffer goes to the device", "[buffered][reader]")
{
    traced device(bytes(100));
    buffered_reader reader(device, 16);
    CHECK(take(reader, 64) == bytes(64));
    CHECK(device.reads == 1);
    CHECK(reader.buffered() == 0);

    // with something in the buffer, that is served first
    CHECK(take(reader, 4) == bytes(4, 64));
    CHECK(reader.buffered() == 12);
    CHECK(take(reader, 64) == bytes(12, 68));
}

TEST_CASE("peek shows the buffer, and consume takes from it", "[buffered][reader]")
{
    traced device(bytes(40));
    buffered_reader reader(device, 16);
    const const_buffer seen = reader.peek();
    REQUIRE(seen.size() == 16);
    CHECK(seen[0] == std::byte{0});
    CHECK(reader.peek().size() == 16); // not taken
    reader.consume(3);
    CHECK(take(reader, 2) == bytes(2, 3));
    CHECK(reader.buffered() == 11);

    buffered_reader nothing(device, 16);
    device.inner.seek(40);
    CHECK(nothing.peek().empty());
}

TEST_CASE("the offset is that of what was taken, and a seek inside the buffer is free",
          "[buffered][reader]")
{
    traced device(bytes(100));
    buffered_reader reader(device, 32);
    CHECK(reader.offset() == 0);
    CHECK(take(reader, 10) == bytes(10));
    CHECK(reader.offset() == 10);
    CHECK(device.offset() == 32);

    CHECK(reader.seek(20) == 20);
    CHECK(device.seeks == 0);
    CHECK(take(reader, 2) == bytes(2, 20));

    CHECK(reader.seek(90) == 90); // outside: the device moves, the buffer is dropped
    CHECK(device.seeks == 1);
    CHECK(reader.buffered() == 0);
    CHECK(take(reader, 2) == bytes(2, 90));

    CHECK(reader.seek(5) == 5); // back
    CHECK(take(reader, 2) == bytes(2, 5));
    CHECK(reader.size() == 100);
}

TEST_CASE("a failure of the device is reported by the read that met it", "[buffered][reader]")
{
    bad_device device(bad::after_bytes(4), bytes(40));
    buffered_reader reader(device, 4);
    CHECK(take(reader, 4) == bytes(4));
    error_code ec;
    std::vector<std::byte> out(2);
    CHECK(jio::read(reader, out, &ec).empty());
    CHECK(ec == std::errc::io_error);
    CHECK(reader.is_eof(&ec)); // nothing can be read
    CHECK(ec == std::errc::io_error);
}

TEST_CASE("small writes are collected, and written when the buffer is full", "[buffered][writer]")
{
    traced device;
    {
        buffered_writer writer(device, 32);
        for (int i = 0; i < 100; ++i)
            CHECK(jio::write(writer, bytes(1, i)).empty());
        CHECK(device.writes == 3);
        CHECK(writer.buffered() == 4);
        CHECK(device.data().size() == 96);
    } // the rest goes when the adaptor is destroyed
    CHECK(device.writes == 4);
    CHECK(device.data() == bytes(100));
}

TEST_CASE("flush and sync write what is collected", "[buffered][writer]")
{
    traced device;
    buffered_writer writer(device, 64);
    CHECK(jio::write(writer, bytes(10)).empty());
    CHECK(device.data().empty());
    CHECK(writer.offset() == 10);
    writer.flush();
    CHECK(device.data() == bytes(10));
    CHECK(writer.buffered() == 0);
    CHECK(device.syncs == 0);

    CHECK(jio::write(writer, bytes(5, 10)).empty());
    jio::sync(writer);
    CHECK(device.syncs == 1);
    CHECK(device.data() == bytes(15));
}

TEST_CASE("a write as large as the buffer goes to the device", "[buffered][writer]")
{
    traced device;
    buffered_writer writer(device, 16);
    CHECK(jio::write(writer, bytes(4)).empty());
    CHECK(jio::write(writer, bytes(64, 4)).empty()); // the buffer is written first
    CHECK(device.writes == 2);
    CHECK(writer.buffered() == 0);
    CHECK(device.data() == bytes(68));
}

TEST_CASE("a seek writes what is collected first", "[buffered][writer]")
{
    traced device;
    buffered_writer writer(device, 64);
    CHECK(jio::write(writer, bytes(10)).empty());
    CHECK(writer.seek(2) == 2);
    CHECK(device.data() == bytes(10));
    CHECK(jio::write(writer, bytes(2, 100)).empty());
    writer.flush();
    CHECK(device.data()[2] == std::byte{100});
    CHECK(device.data().size() == 10);
}

TEST_CASE("a failed flush keeps what was not written, and the destructor drops the failure",
          "[buffered][writer]")
{
    bad_device device(bad::after_bytes(0));
    CHECK_NOTHROW(
        [&]
        {
            buffered_writer writer(device, 16);
            CHECK(jio::write(writer, bytes(4)).empty()); // accepted: it has not failed yet
            error_code ec;
            writer.flush(&ec);
            CHECK(ec == std::errc::io_error);
            CHECK(writer.buffered() == 4);
            CHECK_THROWS_AS(writer.flush(), io_error);
            CHECK(writer.buffered() == 4);
            // a write that needs the room makes the flush, and reports it, taking nothing
            const auto rest = jio::write(writer, bytes(16, 10), &ec);
            CHECK(ec == std::errc::io_error);
            CHECK(rest.size() == 16);
        }());
}

TEST_CASE("the destructor writes what is collected", "[buffered][writer]")
{
    traced device;
    {
        buffered_writer writer(device, 16);
        CHECK(jio::write(writer, bytes(4)).empty());
    }
    CHECK(device.data() == bytes(4));
}

TEST_CASE("close writes what is collected and leaves nothing for the destructor",
          "[buffered][writer]")
{
    traced device;
    {
        buffered_writer writer(device, 64);
        static_assert(closable<buffered_writer<traced>> && closable<buffered_reader<traced>>);
        CHECK(jio::write(writer, bytes(10)).empty());
        error_code ec;
        writer.close(&ec);
        CHECK(!ec);
        CHECK(device.data() == bytes(10));
        CHECK(device.writes == 1);
    }
    CHECK(device.writes == 1);
}

TEST_CASE("a close that reports in the error code drops what could not be written",
          "[buffered][writer]")
{
    bad_device device(bad::after_bytes(0));
    buffered_writer writer(device, 16);
    CHECK(jio::write(writer, bytes(4)).empty());
    error_code ec;
    writer.close(&ec);
    CHECK(ec == std::errc::io_error);
    CHECK(writer.buffered() == 0);
}

TEST_CASE("a close that throws keeps what is not written, and the destructor tries again",
          "[buffered][writer]")
{
    bad_device device(bad::on_call(0)); // the first write fails, once
    {
        buffered_writer writer(device, 16);
        CHECK(jio::write(writer, bytes(4)).empty());
        CHECK_THROWS_AS(writer.close(), io_error);
        CHECK(writer.buffered() == 4);
    }
    CHECK(data_of(device.memory()) == bytes(4));
}
