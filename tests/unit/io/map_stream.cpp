#include <jio/jio.hpp>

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

    class temp_file
    {
    public:
        temp_file()
        {
            static std::atomic<int> counter{0};
            static const unsigned run = std::random_device{}();
            m_native = fs::temp_directory_path() /
                       ("jetio-mapstream-" + std::to_string(run) + "-" + std::to_string(counter++));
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

    std::vector<std::byte> bytes(std::size_t n, int first = 0)
    {
        std::vector<std::byte> v(n);
        for (std::size_t i = 0; i < n; ++i)
            v[i] = static_cast<std::byte>((first + static_cast<int>(i)) & 0xff);
        return v;
    }

    std::vector<std::byte> take(auto &device, std::size_t n)
    {
        std::vector<std::byte> out(n);
        out.resize(jio::read(device, out).size());
        return out;
    }
} // namespace

TEST_CASE("map adaptors provide what the protocol asks", "[map_stream][concepts]")
{
    using reader_type = map_reader<file_rd_map>;
    using writer_type = map_writer<file_wr_map>;
    static_assert(read_map<file_rd_map> && !reader<file_rd_map>);
    static_assert(reader<reader_type> && is_eofer<reader_type> && sequence<reader_type> &&
                  random_access<reader_type> && forward_access<reader_type> && sizer<reader_type> &&
                  !writer<reader_type> && !read_map<reader_type> && closable<reader_type>);
    static_assert(write_map<file_wr_map> && !writer<file_wr_map>);
    static_assert(writer<writer_type> && sequence<writer_type> && random_access<writer_type> &&
                  forward_access<writer_type> && sizer<writer_type> && syncer<writer_type> &&
                  truncater<writer_type> && !reader<writer_type> && !write_map<writer_type> &&
                  closable<writer_type>);
}

TEST_CASE("a reader over a map reads in parts and knows where the data ends", "[map_stream]")
{
    temp_file file;
    const auto data = bytes(1000);
    {
        file_writer writer(file.get(), open_mode::empty);
        CHECK(jio::write(writer, data).empty());
    }
    file_rd_map map(file.get());
    map_reader reader(map);
    CHECK(reader.size() == 1000);
    CHECK(reader.offset() == 0);
    CHECK(!reader.is_eof());
    CHECK(take(reader, 10) == bytes(10));
    CHECK(reader.offset() == 10);

    CHECK(reader.seek(990) == 990);
    CHECK(take(reader, 100) == bytes(10, 990)); // what there is
    CHECK(reader.is_eof());
    CHECK(take(reader, 100).empty());

    CHECK(reader.seek(5000) == 5000); // beyond the end: nothing is read
    CHECK(take(reader, 1).empty());
    CHECK(reader.seek_forward(5100) == 5100);

    reader.seek(0);
    CHECK(read_full(reader, mutable_buffer{}).empty());
}

TEST_CASE("a reader over a map is what copy reads as a stream", "[map_stream]")
{
    temp_file file;
    const auto data = bytes(300'000);
    {
        file_writer writer(file.get(), open_mode::empty);
        CHECK(jio::write(writer, data).empty());
    }
    file_rd_map map(file.get());
    map_reader reader(map);
    memory_device<> destination;
    CHECK(copy_n(reader, destination, data.size()) ==
          data.size()); // the scratch buffer of a stream
    CHECK(destination.underlying().data == data);
}

TEST_CASE("a writer over a map writes at its offset and grows the file", "[map_stream]")
{
    temp_file file;
    {
        file_wr_map map(file.get(), open_mode::create);
        map_writer writer(map);
        CHECK(jio::write(writer, bytes(10)).empty());
        CHECK(writer.offset() == 10);
        CHECK(writer.size() == 10);

        CHECK(writer.seek(4) == 4);
        CHECK(jio::write(writer, bytes(3, 100)).empty());
        CHECK(writer.size() == 10);

        CHECK(writer.seek(20) == 20); // beyond the end: the file grows, with zeros between
        CHECK(jio::write(writer, bytes(2, 200)).empty());
        CHECK(writer.size() == 22);
        writer.sync();
        CHECK(writer.truncate(21) == 21);
    }
    file_reader reader(file.get());
    std::vector<std::byte> back(21);
    CHECK(read_full(reader, back).size() == 21);
    CHECK(back[3] == std::byte{3});
    CHECK(back[4] == std::byte{100});
    CHECK(back[6] == std::byte{102});
    CHECK(back[7] == std::byte{7});
    CHECK(back[10] == std::byte{0});
    CHECK(back[20] == std::byte{200});
}

TEST_CASE("a writer over a map that cannot grow reports it, with no progress", "[map_stream]")
{
    std::array<std::byte, 8> storage{};
    memory_device<mutable_buffer_represent> device{mutable_buffer_represent{storage}};
    map_writer writer(device);
    CHECK(jio::write(writer, bytes(8)).empty());
    error_code ec;
    const auto data = bytes(4);
    const const_buffer rest = jio::write(writer, data, &ec);
    CHECK(ec);
    CHECK(rest.size() == 4);
    CHECK(writer.offset() == 8);
    CHECK_THROWS_AS(jio::write(writer, data), io_error);
}
