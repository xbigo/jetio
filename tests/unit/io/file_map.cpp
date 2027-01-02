#include <jio/jio.hpp>

#include <atomic>
#include <cstring>
#include <filesystem>
#include <random>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

using namespace jio;

namespace
{
    namespace fs = std::filesystem;

    /// A name in the temporary directory, unique to the process and the test; the file, if any,
    /// is removed with the object.
    class temp_file
    {
    public:
        temp_file()
        {
            static std::atomic<int> counter{0};
            static const unsigned run = std::random_device{}();
            m_native = fs::temp_directory_path() /
                       ("jetio-map-" + std::to_string(run) + "-" + std::to_string(counter++));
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

    void put(const path &file, const std::vector<std::byte> &data)
    {
        file_writer writer(file, open_mode::empty);
        CHECK(jio::write(writer, data).empty());
    }

    std::vector<std::byte> contents(const path &file)
    {
        file_reader reader(file);
        std::vector<std::byte> out(reader.size());
        CHECK(jio::read_full(reader, out).size() == out.size());
        return out;
    }

    bool same(const_buffer a, const std::vector<std::byte> &b)
    {
        return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin());
    }

    // a size that is not a multiple of a page, and a range that starts inside one
    constexpr std::size_t file_size = 200'000;
} // namespace

TEST_CASE("file maps model the protocol", "[file_map][concepts]")
{
    static_assert(read_map<file_rd_map> && sizer<file_rd_map> && !write_map<file_rd_map> &&
                  !reader<file_rd_map> && !sequence<file_rd_map> && !random_access<file_rd_map>);
    static_assert(write_map<file_wr_map> && syncer<file_wr_map> && truncater<file_wr_map> &&
                  !read_map<file_wr_map> && !writer<file_wr_map>);
    static_assert(read_map<file_map> && write_map<file_map> && syncer<file_map> &&
                  truncater<file_map>);
    static_assert(read_view<file_rd_view> && !write_view<file_rd_view> && write_view<file_wr_view>);
    static_assert(std::is_move_constructible_v<file_map> &&
                  !std::is_copy_constructible_v<file_map>);
}

TEST_CASE("a read view is the bytes of the range", "[file_map]")
{
    temp_file file;
    const auto data = bytes(file_size);
    put(file.get(), data);
    file_rd_map map(file.get());
    CHECK(map.size() == file_size);

    const auto all = jio::view_rd(map, {0, unknown_offset});
    CHECK(same(jio::address(all), data));

    // from inside a page, to the end, and a part in the middle
    const auto tail = jio::view_rd(map, {5000, unknown_offset});
    CHECK(same(jio::address(tail), std::vector(data.begin() + 5000, data.end())));
    const auto part = jio::view_rd(map, {70001, 70011});
    CHECK(same(jio::address(part), std::vector(data.begin() + 70001, data.begin() + 70011)));

    // views are independent of each other and of the map
    file_rd_view kept = [&]
    {
        file_rd_map other(file.get());
        return jio::view_rd(other, {10, 20});
    }();
    CHECK(same(jio::address(kept), std::vector(data.begin() + 10, data.begin() + 20)));
}

TEST_CASE("a range that is empty gives an empty view, one beyond the file is an error",
          "[file_map]")
{
    temp_file file;
    put(file.get(), bytes(100));
    file_rd_map map(file.get());

    CHECK(jio::address(jio::view_rd(map, {0, 0})).empty());
    CHECK(jio::address(jio::view_rd(map, {100, unknown_offset})).empty());
    CHECK(jio::address(jio::view_rd(map, {100, 100})).empty());

    error_code ec;
    CHECK(jio::address(jio::view_rd(map, {0, 101}, &ec)).empty());
    CHECK(ec == std::errc::invalid_argument);
    CHECK(jio::address(jio::view_rd(map, {101, unknown_offset}, &ec)).empty());
    CHECK(ec == std::errc::invalid_argument);
    CHECK_THROWS_AS(jio::view_rd(map, {0, 101}), io_error);
    CHECK(jio::address(jio::view_rd(map, {1, 2}, &ec)).size() == 1);
    CHECK(!ec); // cleared

    temp_file none;
    put(none.get(), {});
    file_rd_map nothing(none.get());
    CHECK(jio::address(jio::view_rd(nothing, {0, unknown_offset})).empty());
}

TEST_CASE("a write view changes the file, and makes it longer if its range ends beyond",
          "[file_map]")
{
    temp_file file;
    auto data = bytes(file_size);
    put(file.get(), data);
    {
        file_wr_map map(file.get(), open_mode::existing);
        const auto view = jio::view_wr(map, {70001, 70011});
        const auto buffer = jio::address(view);
        REQUIRE(buffer.size() == 10);
        std::memset(buffer.data(), 0xee, buffer.size());
        map.sync();
    }
    std::fill(data.begin() + 70001, data.begin() + 70011, std::byte{0xee});
    CHECK(contents(file.get()) == data);

    {
        file_wr_map map(file.get(), open_mode::existing);
        const auto view = jio::view_wr(map, {file_size - 10, file_size + 5000});
        CHECK(map.size() == file_size + 5000);
        const auto buffer = jio::address(view);
        REQUIRE(buffer.size() == 5010);
        CHECK(buffer[10] == std::byte{0}); // the new bytes are zero
        buffer[5009] = std::byte{7};
    }
    const auto grown = contents(file.get());
    REQUIRE(grown.size() == file_size + 5000);
    CHECK(grown[file_size - 1] == data[file_size - 1]);
    CHECK(grown.back() == std::byte{7});
}

TEST_CASE("a map of a new file grows it by the view", "[file_map]")
{
    temp_file file;
    file_map map(file.get(), open_mode::create_new);
    CHECK(map.size() == 0);
    {
        const auto view = jio::view_wr(map, {0, 6});
        std::memcpy(jio::address(view).data(), "abcdef", 6);
    }
    CHECK(map.size() == 6);
    {
        const auto tail = jio::view_rd(map, {2, unknown_offset});
        CHECK(same(jio::address(tail),
                   std::vector{std::byte{'c'}, std::byte{'d'}, std::byte{'e'}, std::byte{'f'}}));
    } // Windows refuses to truncate a file that is mapped
    CHECK(map.truncate(3) == 3);
    CHECK(jio::address(jio::view_rd(map, {0, unknown_offset})).size() == 3);
}

TEST_CASE("a write view of an unknown end is the end of the file", "[file_map]")
{
    temp_file file;
    put(file.get(), bytes(300));
    file_map map(file.get(), open_mode::existing);
    CHECK(jio::address(jio::view_wr(map, {100, unknown_offset})).size() == 200);
    CHECK(map.size() == 300);
    error_code ec;
    CHECK(jio::address(jio::view_wr(map, {301, unknown_offset}, &ec)).empty());
    CHECK(ec == std::errc::invalid_argument);
}

TEST_CASE("a map that cannot be opened, and a moved map", "[file_map]")
{
    temp_file file;
    const auto missing = file_rd_map::make(file.get());
    REQUIRE(!missing);
    CHECK(missing.error() == std::errc::no_such_file_or_directory);
    CHECK_THROWS_AS(file_map(file.get(), open_mode::existing), io_error);

    put(file.get(), bytes(10));
    file_rd_map map(file.get());
    const auto handle = map.native_handle();
    file_rd_map moved(std::move(map));
    CHECK(moved.native_handle() == handle);
    CHECK(jio::address(jio::view_rd(moved, {0, unknown_offset})).size() == 10);
}

TEST_CASE("a view that was moved from is empty", "[file_map]")
{
    temp_file file;
    put(file.get(), bytes(10));
    file_rd_map map(file.get());
    auto view = jio::view_rd(map, {0, unknown_offset});
    const auto other = std::move(view);
    CHECK(jio::address(other).size() == 10);
    CHECK(jio::address(view).empty()); // NOLINT(bugprone-use-after-move) empty on purpose
    CHECK(jio::address(file_wr_view{}).empty());
}

TEST_CASE("a map closes its file, and the views made before stay valid", "[file_map]")
{
    temp_file file;
    {
        file_writer writer(file.get(), open_mode::empty);
        jio::write(writer, bytes(100));
    }
    static_assert(closable<file_rd_map> && closable<file_wr_map> && closable<file_map> &&
                  closable<file_rd_view> && closable<file_wr_view>);
    file_rd_map map(file.get());
    auto view = jio::view_rd(map, {0, 100});
    error_code ec;
    map.close(&ec);
    CHECK(!ec);
    REQUIRE(jio::address(view).size() == 100);
    CHECK(jio::address(view)[5] == std::byte{5});
    view.close(&ec);
    CHECK(!ec);
    CHECK(jio::address(view).empty());
}
