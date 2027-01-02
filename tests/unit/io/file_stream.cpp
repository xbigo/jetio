#include <jio/jio.hpp>

#include <array>
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <random>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

using namespace jio;

namespace
{
    namespace fs = std::filesystem;

    /// A name in the temporary directory, unique to the process and the test; the file, if any,
    /// is removed with the object.
    class temp_path
    {
    public:
        temp_path()
        {
            static std::atomic<int> counter{0};
            static const unsigned run = std::random_device{}();
            m_native = fs::temp_directory_path() /
                       ("jetio-test-" + std::to_string(run) + "-" + std::to_string(counter++));
            m_path = from_native(m_native.native());
        }
        temp_path(const temp_path &) = delete;
        temp_path &operator=(const temp_path &) = delete;
        ~temp_path()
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
} // namespace

TEST_CASE("file devices model the protocol", "[file_stream][concepts]")
{
    static_assert(reader<file_reader> && is_eofer<file_reader> && sizer<file_reader> &&
                  random_access<file_reader> && forward_access<file_reader> &&
                  !writer<file_reader> && !truncater<file_reader> && !syncer<file_reader>);
    static_assert(writer<file_writer> && syncer<file_writer> && truncater<file_writer> &&
                  sizer<file_writer> && random_access<file_writer> && !reader<file_writer> &&
                  !is_eofer<file_writer>);
    static_assert(reader<file_device> && writer<file_device> && is_eofer<file_device> &&
                  syncer<file_device> && truncater<file_device> && sizer<file_device> &&
                  random_access<file_device>);
    static_assert(std::is_move_constructible_v<file_device> &&
                  !std::is_copy_constructible_v<file_device>);
}

TEST_CASE("a writer makes the file and a reader reads it back", "[file_stream]")
{
    temp_path file;
    const auto data = bytes(10);
    {
        file_writer writer(file.get(), open_mode::create_new);
        CHECK(writer.size() == 0);
        CHECK(jio::write(writer, data).empty());
        CHECK(offset(writer) == 10);
        CHECK(writer.size() == 10);
        jio::sync(writer);
    }

    file_reader reader(file.get());
    CHECK(reader.size() == 10);
    CHECK(!reader.is_eof());
    std::vector<std::byte> out(4);
    CHECK(jio::read(reader, out).size() == 4);
    CHECK(out == bytes(4));
    CHECK(offset(reader) == 4);

    // a short buffer is not the end, a long one gets what is there
    out.resize(20);
    CHECK(jio::read(reader, out).size() == 6);
    CHECK(reader.is_eof());
    CHECK(jio::read(reader, out).empty());
}

TEST_CASE("seeking is free and the data follows the offset", "[file_stream]")
{
    temp_path file;
    put(file.get(), bytes(10));
    file_reader reader(file.get());

    CHECK(seek(reader, 7) == 7);
    std::vector<std::byte> out(5);
    CHECK(jio::read(reader, out).size() == 3);
    CHECK(out[0] == std::byte{7});

    CHECK(seek(reader, 2) == 2);
    CHECK(jio::read(reader, mutable_buffer(out).first(2)).size() == 2);
    CHECK(out[1] == std::byte{3});

    CHECK(seek_forward(reader, 9) == 9);
    CHECK(jio::read(reader, out).size() == 1);

    // beyond the end: no data, no error
    error_code ec;
    CHECK(seek(reader, 1000, &ec) == 1000);
    CHECK(!ec);
    CHECK(reader.is_eof());
    CHECK(jio::read(reader, out, &ec).empty());
    CHECK(!ec);
}

TEST_CASE("devices on the same file keep their own offsets", "[file_stream]")
{
    temp_path file;
    put(file.get(), bytes(10));
    file_reader a(file.get());
    file_reader b(file.get());
    std::vector<std::byte> out(3);
    jio::read(a, out);
    CHECK(offset(a) == 3);
    CHECK(offset(b) == 0);
    jio::read(b, out);
    CHECK(out == bytes(3));
    CHECK(offset(a) == 3);
}

TEST_CASE("writing beyond the end grows the file with zeros", "[file_stream]")
{
    temp_path file;
    file_device device(file.get(), open_mode::create);
    seek(device, 4);
    const auto data = bytes(2, 100);
    CHECK(jio::write(device, data).empty());
    CHECK(device.size() == 6);

    seek(device, 0);
    std::vector<std::byte> out(6);
    CHECK(jio::read(device, out).size() == 6);
    CHECK(out == std::vector<std::byte>{std::byte{0}, std::byte{0}, std::byte{0}, std::byte{0},
                                        std::byte{100}, std::byte{101}});
}

TEST_CASE("an empty buffer is no work", "[file_stream]")
{
    temp_path file;
    file_device device(file.get(), open_mode::create);
    CHECK(jio::write(device, const_buffer{}).empty());
    CHECK(jio::read(device, mutable_buffer{}).empty());
    CHECK(device.size() == 0);
}

#ifndef _WIN32
TEST_CASE("a device that is not a regular file has no known size", "[file_stream]")
{
    file_reader zero("/dev/zero"_path);
    CHECK(zero.size() == unknown_size);
    CHECK(!zero.is_eof());
    std::vector<std::byte> out(4, std::byte{1});
    CHECK(jio::read(zero, out).size() == 4);
    CHECK(out == std::vector<std::byte>(4, std::byte{0}));
}
#endif

TEST_CASE("truncate sets the size and keeps the offset", "[file_stream]")
{
    temp_path file;
    file_device device(file.get(), open_mode::empty);
    jio::write(device, bytes(10));

    CHECK(jio::truncate(device, 4) == 4);
    CHECK(device.size() == 4);
    CHECK(offset(device) == 10);

    CHECK(jio::truncate(device, 8) == 8); // new space reads as zero
    seek(device, 0);
    std::vector<std::byte> out(8);
    CHECK(jio::read(device, out).size() == 8);
    CHECK(out[3] == std::byte{3});
    CHECK(out[4] == std::byte{0});
    CHECK(out[7] == std::byte{0});

    // too large for the file system: an error, and the size is unchanged
    error_code ec;
    CHECK(jio::truncate(device, size64_t{1} << 63, &ec) == 8);
    CHECK(ec == std::errc::file_too_large);
    CHECK_THROWS_AS(jio::truncate(device, size64_t{1} << 63), io_error);
}

TEST_CASE("open modes", "[file_stream]")
{
    temp_path file;

    SECTION("existing needs the file")
    {
        const auto missing = file_device::make(file.get(), open_mode::existing);
        REQUIRE(!missing);
        CHECK(missing.error() == std::errc::no_such_file_or_directory);
        CHECK_THROWS_AS(file_device(file.get(), open_mode::existing), io_error);
        // the exception says which file
        try
        {
            file_reader reader(file.get());
            FAIL("no exception");
        }
        catch (const io_error &e)
        {
            CHECK(std::string_view(e.what()).contains(std::string_view(file.get().str())));
            CHECK(e.code() == std::errc::no_such_file_or_directory);
        }
        CHECK_THROWS_AS(file_reader(file.get()), io_error);
        const auto missing_reader = file_reader::make(file.get());
        REQUIRE(!missing_reader);
        CHECK(missing_reader.error() == std::errc::no_such_file_or_directory);
    }

    SECTION("create_new needs no file")
    {
        const auto first = file_writer::make(file.get(), open_mode::create_new);
        CHECK(first);
        const auto second = file_writer::make(file.get(), open_mode::create_new);
        REQUIRE(!second);
        CHECK(second.error() == std::errc::file_exists);
    }

    SECTION("create keeps the data, empty drops it")
    {
        put(file.get(), bytes(5));
        {
            file_device kept(file.get(), open_mode::create);
            CHECK(kept.size() == 5);
        }
        {
            file_device existing(file.get(), open_mode::existing);
            CHECK(existing.size() == 5);
        }
        {
            file_device emptied(file.get(), open_mode::empty);
            CHECK(emptied.size() == 0);
        }
    }

    SECTION("a directory is not a place to write")
    {
        const auto dir =
            file_writer::make(from_native(fs::temp_directory_path().native()), open_mode::existing);
        REQUIRE(!dir);
#ifdef _WIN32
        CHECK(dir.error() == std::errc::permission_denied);
#else
        CHECK(dir.error() == std::errc::is_a_directory);
#endif
    }
}

namespace
{
    /// The size of the file that the handle of the system is the handle of, by the system
    size64_t size_by_system(native_handle_type handle)
    {
#ifdef _WIN32
        LARGE_INTEGER info;
        REQUIRE(::GetFileSizeEx(handle, &info));
        return static_cast<size64_t>(info.QuadPart);
#else
        struct stat info;
        REQUIRE(::fstat(handle, &info) == 0);
        return static_cast<size64_t>(info.st_size);
#endif
    }
} // namespace

TEST_CASE("the native handle is the handle of the file of the device", "[file_stream]")
{
    temp_path file;
    file_device device(file.get(), open_mode::empty);
    jio::write(device, bytes(10));
    CHECK(size_by_system(device.native_handle()) == 10);

    file_reader reader(file.get());
    CHECK(reader.native_handle() != device.native_handle());
    CHECK(size_by_system(reader.native_handle()) == 10);
    file_writer writer(file.get(), open_mode::existing);
    CHECK(size_by_system(writer.native_handle()) == 10);

    // the handle moves with the device
    const auto handle = device.native_handle();
    file_device moved = std::move(device);
    CHECK(moved.native_handle() == handle);
}

namespace
{
    /// A handle of the same file, which the caller of the test owns
    native_handle_type duplicate(native_handle_type handle)
    {
#ifdef _WIN32
        HANDLE copy = nullptr;
        REQUIRE(::DuplicateHandle(::GetCurrentProcess(), handle, ::GetCurrentProcess(), &copy, 0,
                                  FALSE, DUPLICATE_SAME_ACCESS));
        return copy;
#else
        const int copy = ::dup(handle);
        REQUIRE(copy >= 0);
        return copy;
#endif
    }

    void set_position(native_handle_type handle, std::int64_t position)
    {
#ifdef _WIN32
        LARGE_INTEGER to;
        to.QuadPart = position;
        REQUIRE(::SetFilePointerEx(handle, to, nullptr, FILE_BEGIN));
#else
        REQUIRE(::lseek(handle, static_cast<off_t>(position), SEEK_SET) == position);
#endif
    }

    bool is_open(native_handle_type handle)
    {
#ifdef _WIN32
        DWORD flags = 0;
        return ::GetHandleInformation(handle, &flags) != 0;
#else
        return ::fcntl(handle, F_GETFD) != -1;
#endif
    }

    void close_handle(native_handle_type handle)
    {
#ifdef _WIN32
        ::CloseHandle(handle);
#else
        ::close(handle);
#endif
    }

    /// The two ends of a pipe: handles that have no position
    std::pair<native_handle_type, native_handle_type> make_pipe()
    {
#ifdef _WIN32
        HANDLE in = nullptr, out = nullptr;
        REQUIRE(::CreatePipe(&in, &out, nullptr, 0));
        return {in, out};
#else
        int ends[2];
        REQUIRE(::pipe(ends) == 0);
        return {ends[0], ends[1]};
#endif
    }
} // namespace

TEST_CASE("a device takes the handle of the caller", "[file_stream]")
{
    temp_path file;
    file_device origin(file.get(), open_mode::empty);
    jio::write(origin, bytes(10));

    native_handle_type handle = duplicate(origin.native_handle());
    set_position(handle, 4); // the device starts where the handle is
    {
        file_reader reader(adopt, handle);
        CHECK(reader.native_handle() == handle);
        CHECK(offset(reader) == 4);
        std::vector<std::byte> out(3);
        CHECK(jio::read(reader, out).size() == 3);
        CHECK(out[0] == std::byte{4});
        CHECK(reader.size() == 10);
    }
    CHECK(!is_open(handle)); // the device closed it

    // a duplicate shares the position of the file: it is set again
    handle = duplicate(origin.native_handle());
    set_position(handle, 0);
    {
        auto writer = file_writer::make(adopt, handle);
        REQUIRE(writer);
        CHECK(offset(*writer) == 0);
        jio::write(*writer, bytes(2, 100));
    }
    handle = duplicate(origin.native_handle());
    set_position(handle, 0);
    auto device = file_device::make(adopt, handle);
    REQUIRE(device);
    std::vector<std::byte> out(2);
    CHECK(jio::read(*device, out).size() == 2);
    CHECK(out[0] == std::byte{100});
}

TEST_CASE("a handle that has no position is refused, and stays the caller's", "[file_stream]")
{
    const auto [in, out] = make_pipe();
    const auto refused = file_reader::make(adopt, in);
    REQUIRE(!refused);
    CHECK(refused.error() == std::errc::invalid_seek);
    CHECK(is_open(in));
    CHECK_THROWS_AS(file_device(adopt, out), io_error);
    CHECK(is_open(out));
    close_handle(in);
    close_handle(out);
}

TEST_CASE("a moved device is the same device", "[file_stream]")
{
    temp_path file;
    file_device first(file.get(), open_mode::create);
    jio::write(first, bytes(3));

    file_device second(std::move(first));
    CHECK(offset(second) == 3);
    CHECK(second.size() == 3);

    file_device third(file.get(), open_mode::create);
    third = std::move(second);
    CHECK(offset(third) == 3);
}

TEST_CASE("a failed open is the error of the open", "[file_stream]")
{
    temp_path file;
    const auto missing = file_device::make(file.get() / "no/such"_path, open_mode::existing);
    REQUIRE(!missing);
    CHECK(missing.error() == std::errc::no_such_file_or_directory);
}

#ifdef __linux__
TEST_CASE("a write that fails reports it and writes nothing", "[file_stream]")
{
    file_writer full("/dev/full"_path, open_mode::existing);
    const auto data = bytes(4);
    error_code ec;
    CHECK(jio::write(full, data, &ec).size() == 4);
    CHECK(ec == std::errc::no_space_on_device);
    CHECK(offset(full) == 0);
    CHECK_THROWS_AS(jio::write(full, data), io_error);
}
#endif

TEST_CASE("make gives the device, or the error of the open", "[file_stream]")
{
    temp_path file;
    const auto missing = file_reader::make(file.get());
    REQUIRE(!missing);
    CHECK(missing.error() == std::errc::no_such_file_or_directory);

    auto made = file_device::make(file.get(), open_mode::create);
    REQUIRE(made);
    CHECK(jio::write(*made, bytes(3)).empty());
    CHECK(made->size() == 3);

    // it goes on with the operations of the device
    const auto file_size =
        file_reader::make(file.get())
            .and_then([](file_reader &&reader) { return attempt(&file_reader::size, reader); });
    CHECK(file_size.value() == 3);
}

TEST_CASE("close closes the handle and moves the device from", "[file_stream]")
{
    temp_path file;
    file_device origin(file.get(), open_mode::empty);
    native_handle_type handle = duplicate(origin.native_handle());
    error_code ec = std::make_error_code(std::errc::io_error);
    {
        file_device device(adopt, handle);
        static_assert(closable<file_device> && closable<file_reader> && closable<file_writer>);
        CHECK(is_open(handle));
        device.close(&ec);
        CHECK(!ec);
        CHECK(!is_open(handle));
    }

    file_reader reader(file.get());
    CHECK_NOTHROW(reader.close());
}

#include <filesystem>

TEST_CASE("create_parent_dir makes the directories above a new file", "[file_stream]")
{
    temp_path base;
    const path dir = base.get() / "a"_path / "b"_path;
    const path file = dir / "f"_path;
    CHECK_THROWS_AS(file_writer(file, open_mode::create), io_error);
    CHECK(!std::filesystem::exists(std::filesystem::path(to_native(dir))));

    {
        file_writer writer(file, open_mode::create, open_flags::create_parent_dir);
        CHECK(jio::write(writer, bytes(3)).empty());
    }
    CHECK(std::filesystem::exists(std::filesystem::path(to_native(file))));

    // for a file that must exist there is nothing to make
    CHECK(!file_device::make(base.get() / "x"_path / "f"_path, open_mode::existing,
                             open_flags::create_parent_dir));
    CHECK(!std::filesystem::exists(std::filesystem::path(to_native(base.get() / "x"_path))));
    std::error_code ignored;
    std::filesystem::remove_all(std::filesystem::path(to_native(base.get())), ignored);
}

TEST_CASE("remove_on_close removes the file at the close, or at the destruction", "[file_stream]")
{
    temp_path file;
    const std::filesystem::path native(to_native(file.get()));
    {
        file_device device(file.get(), open_mode::create, open_flags::remove_on_close);
        CHECK(std::filesystem::exists(native));
        CHECK(jio::write(device, bytes(4)).empty());
    }
    CHECK(!std::filesystem::exists(native));

    file_writer writer(file.get(), open_mode::create_new, open_flags::remove_on_close);
    CHECK(std::filesystem::exists(native));
    error_code ec;
    writer.close(&ec);
    CHECK(!ec);
    CHECK(!std::filesystem::exists(native));
}
