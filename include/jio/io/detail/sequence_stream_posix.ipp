#pragma once

// The sequence streams on POSIX, see sequence_stream.ipp.

#include <jio/io/detail/native_posix.ipp>
#include <jio/io/sequence_stream.hpp>

#include <unistd.h>

#include <algorithm>
#include <cstddef>
#include <memory>

namespace jio::detail
{
    template <file_access Access> class sequence_stream
    {
    public:
        static constexpr bool readable = Access != file_access::write;
        static constexpr bool writable = Access != file_access::read;

        /// Takes the open `fd`. The destructor reports through `ec`, which may be null.
        explicit sequence_stream(int fd) noexcept : m_fd(fd) {}
        sequence_stream(const sequence_stream &) = delete;
        sequence_stream &operator=(const sequence_stream &) = delete;

        ~sequence_stream()
        {
            if (m_fd != -1)
            {
                error_code dropped;
                close(&dropped);
            }
        }

        /// Closes the handle, and reports in `ec`. Nothing is left to close afterwards.
        void close(error_code_ptr ec)
        {
            const auto h = std::exchange(m_fd, -1);
            if (::close(h) == -1)
                set_error_or_throw(ec, errno_code());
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

    private:
        int m_fd{-1};
    };

    /// Takes `fd`; if the allocation throws, the handle is still the
    /// caller's.
    template <file_access Access> std::unique_ptr<sequence_stream<Access>> adopt_sequence(int fd)
    {
        JIO_Expects_critical(fd >= 0);
        auto device = std::make_unique<sequence_stream<Access>>(fd);
        return device;
    }
} // namespace jio::detail
