#include <jio/jio.hpp>

#include <cstddef>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/socket.h>
#include <unistd.h>

#include <csignal>
#endif

using namespace jio;

namespace
{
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

    bool is_open(native_handle_type handle)
    {
#ifdef _WIN32
        DWORD flags = 0;
        return ::GetHandleInformation(handle, &flags) != 0;
#else
        return ::fcntl(handle, F_GETFD) != -1;
#endif
    }

    std::vector<std::byte> bytes(std::size_t n, int first = 0)
    {
        std::vector<std::byte> v(n);
        for (std::size_t i = 0; i < n; ++i)
            v[i] = static_cast<std::byte>((first + static_cast<int>(i)) & 0xff);
        return v;
    }
} // namespace

TEST_CASE("sequence devices only read and write", "[sequence_stream][concepts]")
{
    static_assert(reader<sequence_reader> && !writer<sequence_reader>);
    static_assert(writer<sequence_writer> && !reader<sequence_writer>);
    static_assert(reader<sequence_device> && writer<sequence_device>);
    static_assert(!sequence<sequence_reader> && !random_access<sequence_reader> &&
                  !forward_access<sequence_reader> && !sizer<sequence_reader> &&
                  !is_eofer<sequence_reader> && !syncer<sequence_writer> &&
                  !truncater<sequence_writer> && !sequence<sequence_device>);
    static_assert(std::is_move_constructible_v<sequence_device> &&
                  !std::is_copy_constructible_v<sequence_device>);
}

TEST_CASE("what a pipe carries is read, and its end is an empty read", "[sequence_stream]")
{
    const auto [in, out] = make_pipe();
    sequence_reader source(adopt, in);
    CHECK(source.native_handle() == in);
    {
        sequence_writer sink(adopt, out);
        CHECK(sink.native_handle() == out);
        CHECK(jio::write(sink, bytes(5)).empty());
        CHECK(jio::write(sink, const_buffer{}).empty());
    } // the writer closes its end

    CHECK(!is_open(out));
    std::vector<std::byte> data(8);
    CHECK(jio::read(source, data).size() == 5);
    CHECK(jio::read(source, data).empty());
    CHECK(jio::read(source, data).empty()); // and stays the end
}

TEST_CASE("a device closes the handle it took", "[sequence_stream]")
{
    const auto [in, out] = make_pipe();
    {
        sequence_reader source(adopt, in);
        CHECK(is_open(in));
    }
    CHECK(!is_open(in));
    {
        sequence_writer sink(adopt, out);
    }
    CHECK(!is_open(out));
}

TEST_CASE("a moved device is the same device", "[sequence_stream]")
{
    const auto [in, out] = make_pipe();
    sequence_reader source(adopt, in);
    sequence_reader moved(std::move(source));
    CHECK(moved.native_handle() == in);
    const auto [in2, out2] = make_pipe();
    sequence_reader other(adopt, in2);
    other = std::move(moved); // the handle that `other` had is closed
    CHECK(!is_open(in2));
    CHECK(other.native_handle() == in);
    CHECK(is_open(in));
    sequence_writer sink1(adopt, out);
    sequence_writer sink2(adopt, out2);
}

#ifndef _WIN32
TEST_CASE("a socket is read and written from both ends", "[sequence_stream]")
{
    int ends[2];
    REQUIRE(::socketpair(AF_UNIX, SOCK_STREAM, 0, ends) == 0);
    sequence_device a(adopt, ends[0]);
    sequence_device b(adopt, ends[1]);
    CHECK(jio::write(a, bytes(3, 10)).empty());
    CHECK(jio::write(b, bytes(2, 50)).empty());
    std::vector<std::byte> data(8);
    const auto got_b = jio::read(b, data);
    REQUIRE(got_b.size() == 3);
    CHECK(got_b[0] == std::byte{10});
    const auto got_a = jio::read(a, data);
    REQUIRE(got_a.size() == 2);
    CHECK(got_a[0] == std::byte{50});
}

TEST_CASE("a write to a pipe that nobody reads is the error of the system", "[sequence_stream]")
{
    std::signal(SIGPIPE, SIG_IGN); // the program's to do, not the library's
    const auto [in, out] = make_pipe();
    ::close(in);
    sequence_writer sink(adopt, out);
    error_code ec;
    const auto rest = jio::write(sink, bytes(4), &ec);
    CHECK(ec == std::errc::broken_pipe);
    CHECK(rest.size() == 4);
    CHECK_THROWS_AS(jio::write(sink, bytes(4)), io_error);
}
#endif

#ifdef __linux__
TEST_CASE("close closes the handle of a sequence device", "[sequence_stream]")
{
    const auto [in, out] = make_pipe();
    static_assert(closable<sequence_reader> && closable<sequence_writer> &&
                  closable<sequence_device>);
    sequence_reader source(adopt, in);
    sequence_writer sink(adopt, out);
    error_code ec = std::make_error_code(std::errc::io_error);
    source.close(&ec);
    CHECK(!ec);
    CHECK(!is_open(in));
    source.close(&ec);
    CHECK(!ec);
    CHECK_NOTHROW(sink.close());
    CHECK(!is_open(out));
}
#endif
