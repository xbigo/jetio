#include <jio/jio.hpp>

#include <array>
#include <atomic>
#include <cstddef>
#include <filesystem>
#include <random>
#include <vector>

#include <catch2/catch_test_macros.hpp>

using namespace jio;

namespace
{
    namespace fs = std::filesystem;

    std::vector<std::byte> bytes(std::size_t n, int first = 0)
    {
        std::vector<std::byte> v(n);
        for (std::size_t i = 0; i < n; ++i)
            v[i] = static_cast<std::byte>((first + static_cast<int>(i)) & 0xff);
        return v;
    }

    memory_device<> device_of(std::vector<std::byte> data)
    {
        return memory_device<>(vector_buffer_represent{std::move(data), 0});
    }

    const std::vector<std::byte> &data_of(const memory_device<> &device)
    {
        return device.underlying().data;
    }

    std::vector<std::byte> slice(const std::vector<std::byte> &v, std::size_t from, std::size_t to)
    {
        return {v.begin() + static_cast<std::ptrdiff_t>(from),
                v.begin() + static_cast<std::ptrdiff_t>(to)};
    }

    /// A name in the temporary directory; the file, if any, is removed with the object.
    class temp_file
    {
    public:
        temp_file()
        {
            static std::atomic<int> counter{0};
            static const unsigned run = std::random_device{}();
            m_native = fs::temp_directory_path() /
                       ("jetio-copy-" + std::to_string(run) + "-" + std::to_string(counter++));
            m_path = from_native(m_native.native());
        }
        temp_file(const temp_file &) = delete;
        temp_file &operator=(const temp_file &) = delete;
        ~temp_file()
        {
            std::error_code ignored;
            fs::remove(m_native, ignored);
        }
        const path &get() const { return m_path; }

    private:
        fs::path m_native;
        path m_path;
    };
} // namespace

TEST_CASE("write_all writes what the device takes in parts", "[algorithm]")
{
    bad_device device(bad::at_most(3));
    const auto data = bytes(10);
    CHECK(write_all(device, data).empty());
    CHECK(data_of(device.memory()) == data);

    CHECK(write_all(device, const_buffer{}).empty());
}

TEST_CASE("write_all stops at an error and gives what is left", "[algorithm]")
{
    bad_device device(bad::after_bytes(4));
    const auto data = bytes(10);
    error_code ec;
    const const_buffer rest = write_all(device, data, &ec);
    CHECK(ec == std::errc::io_error);
    CHECK(rest.size() == 6);
    CHECK(rest.data() == data.data() + 4);
    CHECK_THROWS_AS(write_all(device, data), io_error);
}

TEST_CASE("copy from a reader to a writer", "[algorithm][copy]")
{
    // counting_device has no views: the data goes through the scratch buffer
    const auto data = bytes(100'000);
    auto from = device_of(data);
    auto to = device_of({});
    counting_device source(from);
    counting_device destination(to);
    static_assert(!read_map<decltype(source)> && !write_map<decltype(destination)>);
    CHECK(jio::copy(source, destination) == data.size());
    CHECK(data_of(to) == data);
    CHECK(destination.offset() == 100'000);

    auto none = device_of({});
    counting_device empty(none);
    CHECK(jio::copy(empty, destination) == 0);
}

TEST_CASE("a device that has views and reads is copied through the views", "[algorithm][copy]")
{
    // from its begin, wherever its offset is
    const auto data = bytes(1000);
    auto source = device_of(data);
    source.seek(400);
    auto destination = device_of(bytes(10, 50));
    destination.seek(3);
    CHECK(jio::copy(source, destination) == 1000);
    CHECK(data_of(destination) == data);
}

TEST_CASE("copy goes through the scratch buffer of the caller", "[algorithm][copy]")
{
    const auto data = bytes(20);
    auto source = device_of(data);
    auto destination = device_of({});
    std::array<std::byte, 7> scratch;
    CHECK(jio::copy(source, destination, mutable_buffer(scratch)) == 20);
    CHECK(data_of(destination) == data);
}

TEST_CASE("copy_n copies a number of bytes, or what there is", "[algorithm][copy]")
{
    const auto data = bytes(25);
    auto source = device_of(data);
    auto destination = device_of({});
    CHECK(copy_n(source, destination, 10) == 10);
    CHECK(data_of(destination) == slice(data, 0, 10));
    CHECK(source.offset() == 10);

    CHECK(copy_n(source, destination, 100) == 15); // the source ended
    CHECK(data_of(destination) == data);
    CHECK(copy_n(source, destination, 0) == 0);
}

TEST_CASE("copy goes on over short reads and short writes", "[algorithm][copy]")
{
    const auto data = bytes(50);
    bad_device bad_source(bad::at_most(3), data);
    bad_device bad_destination(bad::at_most(2));
    counting_device source(bad_source);
    counting_device destination(bad_destination);
    CHECK(jio::copy(source, destination) == 50);
    CHECK(data_of(bad_destination.memory()) == data);
}

TEST_CASE("copy reports the error of the source or of the destination, and what was copied",
          "[algorithm][copy]")
{
    error_code ec;
    {
        bad_device bad_source(bad::after_bytes(5), bytes(20));
        counting_device source(bad_source);
        auto to = device_of({});
        counting_device destination(to);
        CHECK(jio::copy(source, destination, &ec) == 5);
        CHECK(ec == std::errc::io_error);
        CHECK(data_of(to) == bytes(5));
    }
    auto from = device_of(bytes(20));
    counting_device source(from);
    bad_device bad_destination(bad::after_bytes(8));
    counting_device destination(bad_destination);
    CHECK(jio::copy(source, destination, &ec) == 8);
    CHECK(ec == std::errc::io_error);
    from.seek(0);
    counting_device again(from);
    CHECK_THROWS_AS(jio::copy(again, destination), io_error);
}

namespace
{
    void store(const temp_file &file, const std::vector<std::byte> &data)
    {
        file_writer writer(file.get(), open_mode::empty);
        CHECK(write_all(writer, data).empty());
    }

    std::vector<std::byte> load(const temp_file &file)
    {
        file_reader reader(file.get());
        std::vector<std::byte> back(static_cast<std::size_t>(file_reader(file.get()).size()));
        CHECK(read_full(reader, back).size() == back.size());
        return back;
    }
} // namespace

TEST_CASE("copy from a map to a writer", "[algorithm][copy]")
{
    static_assert(!reader<file_rd_map> && read_map<file_rd_map>);
    temp_file file;
    const auto data = bytes(2'500'000); // more than one part of 1 MiB
    store(file, data);
    file_rd_map source(file.get());
    auto destination = device_of({});
    CHECK(jio::copy(source, destination) == data.size());
    CHECK(data_of(destination) == data);

    temp_file empty;
    store(empty, {});
    file_rd_map nothing(empty.get());
    CHECK(jio::copy(nothing, destination) == 0);
}

TEST_CASE("copy from a reader to a map", "[algorithm][copy]")
{
    static_assert(!writer<file_wr_map> && write_map<file_wr_map>);
    temp_file file;
    const auto data = bytes(50'000);
    auto source = device_of(data);
    file_wr_map destination(file.get(), open_mode::create);
    CHECK(jio::copy(source, destination) == data.size());
    CHECK(destination.size() == data.size());
    CHECK(load(file) == data);
}

TEST_CASE("a copy into a map that is longer than the data cuts it back to what it was",
          "[algorithm][copy]")
{
    temp_file file;
    store(file, bytes(100, 100));
    {
        file_wr_map destination(file.get(), open_mode::existing);
        auto source = device_of(bytes(5));
        CHECK(jio::copy(source, destination) == 5);
    }
    const auto back = load(file);
    REQUIRE(back.size() == 100); // not longer, and not a part of 1 MiB
    CHECK(slice(back, 0, 5) == bytes(5));
    CHECK(back[5] == std::byte{105});

    // a source of exactly a part does not make the destination longer by another
    temp_file exact;
    auto whole = device_of(bytes(std::size_t{1} << 20));
    {
        file_wr_map destination(exact.get(), open_mode::create);
        CHECK(jio::copy(whole, destination) == (std::size_t{1} << 20));
    }
    CHECK(load(exact).size() == (std::size_t{1} << 20));
}

TEST_CASE("copy from a map to a map", "[algorithm][copy]")
{
    temp_file from;
    temp_file to;
    const auto data = bytes(2'300'000);
    store(from, data);
    file_rd_map source(from.get());
    {
        file_wr_map destination(to.get(), open_mode::create);
        CHECK(jio::copy(source, destination) == data.size());
        CHECK(destination.size() == data.size());
    }
    CHECK(load(to) == data);
}

TEST_CASE("a part of a device is copied through a window", "[algorithm][copy]")
{
    const auto data = bytes(100);
    auto device = device_of(data);
    sub_device window(device, {10, 50});
    auto destination = device_of({});
    CHECK(jio::copy(window, destination) == 40);
    CHECK(data_of(destination) == slice(data, 10, 50));
}

namespace
{
    /// Writes, and has nothing else: not a map, so a copy to it goes through views of the source.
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

    /// A read_map of memory that counts its views, and fails the second one.
    class failing_map
    {
    public:
        explicit failing_map(std::size_t n) : m_device(device_of(bytes(n))) {}
        size64_t size(error_code_ptr ec = nullptr) const { return jio::size(m_device, ec); }
        buffer_rd_view view_rd(offset64_range rng, error_code_ptr ec = nullptr)
        {
            if (++views == 2)
            {
                set_error_or_throw(ec, std::errc::io_error);
                return {};
            }
            return jio::view_rd(m_device, rng, ec);
        }
        int views = 0;

    private:
        memory_device<> m_device;
    };
} // namespace

TEST_CASE("a copy stops at the first error and makes no view after it", "[algorithm][copy]")
{
    static_assert(read_map<failing_map> && !reader<failing_map>);
    failing_map source(5 * (std::size_t{1} << 20)); // five parts
    sink_only sink;
    error_code ec;
    CHECK(jio::copy(source, sink, &ec) == (std::size_t{1} << 20)); // the first part was copied
    CHECK(ec == std::errc::io_error);
    CHECK(source.views == 2); // not 5
    CHECK(sink.data.size() == (std::size_t{1} << 20));
}
