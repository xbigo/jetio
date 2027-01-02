#pragma once

// The sequence streams on Windows, see sequence_stream.ipp. The calls are synchronous (the
// handle is not overlapped, so they give no OVERLAPPED).

#include <jio/io/detail/native_windows.ipp>
#include <jio/io/sequence_stream.hpp>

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

        /// Takes the open `handle`. The destructor reports through `ec`, which may be null.
        explicit sequence_stream(HANDLE handle) noexcept : m_handle(handle) {}
        sequence_stream(const sequence_stream &) = delete;
        sequence_stream &operator=(const sequence_stream &) = delete;

        ~sequence_stream()
        {
            if (m_handle != nullptr)
            {
                error_code dropped;
                close(&dropped);
            }
        }

        /// Closes the handle, and reports in `ec`. Nothing is left to close afterwards.
        void close(error_code_ptr ec)
        {
            const auto h = std::exchange(m_handle, nullptr);
            if (!::CloseHandle(h))
                set_error_or_throw(ec, windows_code());
            else
                clear_error(ec);
        }

        void *native_handle() const noexcept { return m_handle; }

        mutable_buffer read(mutable_buffer buf, error_code_ptr ec)
            requires readable
        {
            const std::size_t count = std::min(buf.size(), max_transfer);
            if (count == 0)
            {
                clear_error(ec);
                return buf.first(0);
            }
            DWORD got = 0;
            if (!::ReadFile(m_handle, buf.data(), static_cast<DWORD>(count), &got, nullptr))
            {
                const DWORD code = ::GetLastError();
                // the writer of a pipe that closed its end is the end of the data
                if (code != ERROR_BROKEN_PIPE && code != ERROR_HANDLE_EOF)
                {
                    set_error_or_throw(ec, windows_code(code));
                    return buf.first(0);
                }
                got = 0;
            }
            clear_error(ec);
            return buf.first(got);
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
            DWORD put = 0;
            if (!::WriteFile(m_handle, buf.data(), static_cast<DWORD>(count), &put, nullptr))
            {
                set_error_or_throw(ec, windows_code());
                return buf;
            }
            clear_error(ec);
            return buf.last(buf.size() - put);
        }

    private:
        HANDLE m_handle{INVALID_HANDLE_VALUE};
    };

    /// Takes `handle`; if the allocation throws, the handle is still the
    /// caller's.
    template <file_access Access>
    std::unique_ptr<sequence_stream<Access>> adopt_sequence(HANDLE handle)
    {
        JIO_Expects_critical(handle != INVALID_HANDLE_VALUE && handle != nullptr);
        auto device = std::make_unique<sequence_stream<Access>>(handle);
        return device;
    }
} // namespace jio::detail
