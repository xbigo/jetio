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
#include <filesystem>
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

        /// Takes the open file `fd`, and removes the file `remove` (the native path) when it is
        /// closed, if it is not empty.
        explicit file_stream(int fd, std::string remove = {}) noexcept
            : m_fd(fd), m_remove(std::move(remove))
        {
        }
        file_stream(const file_stream &) = delete;
        file_stream &operator=(const file_stream &) = delete;

        ~file_stream()
        {
            if (m_fd != -1)
            {
                error_code dropped;
                close(&dropped);
            }
        }

        /// Closes the handle, removes the file if that was asked, and reports the first failure
        /// in `ec`. Nothing is left to close or to remove afterwards.
        void close(error_code_ptr ec)
        {
            const auto h = std::exchange(m_fd, -1);
            const std::string remove = std::exchange(m_remove, {});
            error_code failure;
            if (::close(h) == -1)
                failure = errno_code();
            if (!remove.empty() && ::unlink(remove.c_str()) == -1 && !failure)
                failure = errno_code();
            if (failure)
                set_error_or_throw(ec, failure);
            else
                clear_error(ec);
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
        std::string m_remove;
    };

    /// Opens `file`.
    /// @throws if the open failed and `open_ec` is null
    /// @return the device, or null if the open failed and `open_ec` is not null
    template <file_access Access>
    std::unique_ptr<file_stream<Access>> open_stream(const path &file, open_mode mode,
                                                     open_flags flags, error_code_ptr open_ec)
    {
        int oflags = O_CLOEXEC;
        switch (Access)
        {
        case file_access::read:
            oflags |= O_RDONLY;
            break;
        case file_access::write:
            oflags |= O_WRONLY;
            break;
        case file_access::read_write:
            oflags |= O_RDWR;
            break;
        }
        switch (mode)
        {
        case open_mode::existing:
            break;
        case open_mode::create:
            oflags |= O_CREAT;
            break;
        case open_mode::create_new:
            oflags |= O_CREAT | O_EXCL;
            break;
        case open_mode::empty:
            oflags |= O_CREAT | O_TRUNC;
            break;
        }

        const std::string native = to_native(file);
        if (has_flag(flags, open_flags::create_parent_dir) && mode != open_mode::existing)
        {
            const auto parent = std::filesystem::path(native).parent_path();
            std::error_code dir_ec;
            if (!parent.empty())
                std::filesystem::create_directories(parent, dir_ec);
            if (dir_ec)
            {
                set_error_or_throw<io_error>(open_ec, dir_ec,
                                             open_ec
                                                 ? std::string()
                                                 : "cannot make the directory of " +
                                                       std::string(std::string_view(file.str())));
                return nullptr;
            }
        }
        const int fd = retry_on_eintr([&] { return ::open(native.c_str(), oflags, 0666); });
        if (fd == -1)
        {
            // the path is in the message of the exception only: the caller of `make` has it
            set_error_or_throw<io_error>(open_ec, errno_code(),
                                         open_ec ? std::string()
                                                 : "cannot open " +
                                                       std::string(std::string_view(file.str())));
            return nullptr;
        }
        try
        {
            return std::make_unique<file_stream<Access>>(
                fd, has_flag(flags, open_flags::remove_on_close) ? native : std::string());
        }
        catch (...)
        {
            ::close(fd);
            throw;
        }
    }

    /// Takes `fd` of the caller. A handle that has no position (a pipe) is refused.
    /// On any failure the handle is still the caller's.
    /// @throws if the handle is refused and `adopt_ec` is null
    /// @return the device, or null if the handle is refused and `adopt_ec` is not null
    template <file_access Access>
    std::unique_ptr<file_stream<Access>> adopt_stream(int fd, error_code_ptr adopt_ec)
    {
        JIO_Expects_critical(fd >= 0);
        if (::lseek(fd, 0, SEEK_CUR) == -1)
        {
            set_error_or_throw<io_error>(adopt_ec, errno_code(),
                                         adopt_ec ? std::string() : "cannot take the handle");
            return nullptr;
        }
        auto device = std::make_unique<file_stream<Access>>(fd);
        return device;
    }
} // namespace jio::detail
