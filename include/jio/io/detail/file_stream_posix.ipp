#pragma once

// The file streams on POSIX, see file_stream.ipp. A handle has one operator, the device: the
// offset is the position of the file description (read, write and lseek), not a copy of it.

#include <jio/io/detail/native_posix.ipp>
#include <jio/io/file_stream.hpp>
#include <jio/path/native.hpp>

#include <fcntl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#include <algorithm>
#include <cstddef>
#include <limits>
#include <memory>
#include <string>
#include <system_error>
#include <utility>

static_assert(sizeof(off_t) == sizeof(jio::offset64_t),
              "file offsets must be 64 bit: define _FILE_OFFSET_BITS=64");

namespace jio::detail
{
    template <file_access Access> class file_stream
    {
    public:
        static constexpr bool readable = Access != file_access::write;
        static constexpr bool writable = Access != file_access::read;

        /// Takes the open file `fd`. The destructor reports through `ec`, which may be null.
        file_stream(int fd, error_code_ptr ec) noexcept : m_fd(fd), m_ec(ec) {}
        file_stream(const file_stream &) = delete;
        file_stream &operator=(const file_stream &) = delete;

        ~file_stream()
        {
            if (::close(m_fd) == -1)
            {
                if (m_ec)
                    *m_ec = errno_code();
            }
            else
            {
                clear_error(m_ec);
            }
        }

        int native_handle() const noexcept { return m_fd; }

        mutable_buffer read(mutable_buffer buf, error_code_ptr ec)
            requires readable
        {
            const std::size_t count = std::min(buf.size(), max_transfer);
            if (count == 0)
            {
                clear_error(ec);
                return buf.first(0);
            }
            const ssize_t got = retry_on_eintr([&] { return ::read(m_fd, buf.data(), count); });
            if (got < 0)
            {
                set_error_or_throw(ec, errno_code());
                return buf.first(0);
            }
            clear_error(ec);
            return buf.first(static_cast<std::size_t>(got));
        }

        const_buffer write(const_buffer buf, error_code_ptr ec)
            requires writable
        {
            const std::size_t count = std::min(buf.size(), max_transfer);
            if (count == 0)
            {
                clear_error(ec);
                return buf;
            }
            const ssize_t put = retry_on_eintr([&] { return ::write(m_fd, buf.data(), count); });
            if (put < 0)
            {
                set_error_or_throw(ec, errno_code());
                return buf;
            }
            clear_error(ec);
            return buf.last(buf.size() - static_cast<std::size_t>(put));
        }

        offset64_t offset(error_code_ptr ec) const
        {
            const off_t position = ::lseek(m_fd, 0, SEEK_CUR);
            if (position == -1)
            {
                set_error_or_throw(ec, errno_code());
                return 0;
            }
            clear_error(ec);
            return static_cast<offset64_t>(position);
        }

        /// @return the offset afterwards; on an error the unchanged offset
        offset64_t seek(offset64_t off, error_code_ptr ec)
        {
            const off_t position = ::lseek(m_fd, static_cast<off_t>(off), SEEK_SET);
            if (position == -1)
            {
                set_error_or_throw(ec, errno_code());
                error_code ignored;
                return offset(&ignored);
            }
            clear_error(ec);
            return static_cast<offset64_t>(position);
        }

        size64_t size(error_code_ptr ec) const
        {
            struct stat info;
            if (retry_on_eintr([&] { return ::fstat(m_fd, &info); }) == -1)
            {
                set_error_or_throw(ec, errno_code());
                return unknown_size;
            }
            clear_error(ec);
            // only a regular file has a size; of a device the system says 0
            return S_ISREG(info.st_mode) ? static_cast<size64_t>(info.st_size) : unknown_size;
        }

        bool is_eof(error_code_ptr ec) const
            requires readable
        {
            error_code failure;
            const size64_t end = size(&failure);
            if (!failure && end == unknown_size) // there is no end to be at
            {
                clear_error(ec);
                return false;
            }
            const offset64_t position = failure ? 0 : offset(&failure);
            if (failure)
            {
                set_error_or_throw(ec, failure);
                return true; // no data can be read
            }
            clear_error(ec);
            return std::cmp_greater_equal(position, end);
        }

        void sync(error_code_ptr ec)
            requires writable
        {
            if (retry_on_eintr([&] { return ::fsync(m_fd); }) == -1)
                set_error_or_throw(ec, errno_code());
            else
                clear_error(ec);
        }

        size64_t truncate(size64_t new_size, error_code_ptr ec)
            requires writable
        {
            const bool fits = new_size <= static_cast<size64_t>(std::numeric_limits<off_t>::max());
            if (!fits)
            {
                set_error_or_throw(ec, std::errc::file_too_large);
            }
            else if (retry_on_eintr(
                         [&] { return ::ftruncate(m_fd, static_cast<off_t>(new_size)); }) == -1)
            {
                set_error_or_throw(ec, errno_code());
            }
            else
            {
                clear_error(ec);
                return new_size;
            }
            // the error is reported; the size is what the file has now
            error_code ignored;
            return size(&ignored);
        }

    private:
        int m_fd{-1};
        error_code_ptr m_ec{nullptr};
    };

    /// Opens `file`; `close_ec` is what the returned device reports its close through, and it is
    /// cleared if the open succeeds.
    /// @throws if the open failed and `open_ec` is null
    /// @return the device, or null if the open failed and `open_ec` is not null
    template <file_access Access>
    std::unique_ptr<file_stream<Access>> open_stream(const path &file, open_mode mode,
                                                     error_code_ptr close_ec,
                                                     error_code_ptr open_ec)
    {
        int flags = O_CLOEXEC;
        switch (Access)
        {
        case file_access::read:
            flags |= O_RDONLY;
            break;
        case file_access::write:
            flags |= O_WRONLY;
            break;
        case file_access::read_write:
            flags |= O_RDWR;
            break;
        }
        switch (mode)
        {
        case open_mode::existing:
            break;
        case open_mode::create:
            flags |= O_CREAT;
            break;
        case open_mode::create_new:
            flags |= O_CREAT | O_EXCL;
            break;
        case open_mode::empty:
            flags |= O_CREAT | O_TRUNC;
            break;
        }

        const std::string native = to_native(file);
        const int fd = retry_on_eintr([&] { return ::open(native.c_str(), flags, 0666); });
        if (fd == -1)
        {
            // the path is in the message of the exception only: the caller of `make` has it
            set_error_or_throw<io_error>(open_ec, errno_code(),
                                         open_ec ? std::string()
                                                 : "cannot open " +
                                                       std::string(std::string_view(file.str())));
            return nullptr;
        }
        clear_error(close_ec);
        try
        {
            return std::make_unique<file_stream<Access>>(fd, close_ec);
        }
        catch (...)
        {
            ::close(fd);
            throw;
        }
    }

    /// Takes `fd` of the caller. A handle that has no position (a pipe) is refused. `close_ec`
    /// is cleared on success; on any failure the handle is still the caller's.
    /// @throws if the handle is refused and `adopt_ec` is null
    /// @return the device, or null if the handle is refused and `adopt_ec` is not null
    template <file_access Access>
    std::unique_ptr<file_stream<Access>> adopt_stream(int fd, error_code_ptr close_ec,
                                                      error_code_ptr adopt_ec)
    {
        JIO_Expects_critical(fd >= 0);
        if (::lseek(fd, 0, SEEK_CUR) == -1)
        {
            set_error_or_throw<io_error>(adopt_ec, errno_code(),
                                         adopt_ec ? std::string() : "cannot take the handle");
            return nullptr;
        }
        auto device = std::make_unique<file_stream<Access>>(fd, close_ec);
        clear_error(close_ec);
        return device;
    }
} // namespace jio::detail
