#pragma once

// The file streams on Windows, see file_stream.ipp. The offset is kept here, not in the file
// pointer of the handle, so devices that share a file do not move each other: each transfer
// gives its own offset in an OVERLAPPED (the handle is not overlapped: the call waits).

#include <jio/file_stream.hpp>
#include <jio/native_path.hpp>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <cstddef>
#include <limits>
#include <memory>
#include <string>
#include <system_error>

namespace jio::detail
{
    /// The most that one call transfers: a DWORD holds it; a read or a write may be short anyway.
    inline constexpr std::size_t max_transfer = std::size_t{1} << 30;

    inline error_code windows_code(DWORD code = ::GetLastError()) noexcept
    {
        return error_code(static_cast<int>(code), std::system_category());
    }

    template <file_access Access> class file_stream
    {
    public:
        static constexpr bool readable = Access != file_access::write;
        static constexpr bool writable = Access != file_access::read;

        /// Takes the open file `handle`, and the offset it starts at. The destructor reports
        /// through `ec`, which may be null.
        file_stream(HANDLE handle, error_code_ptr ec, offset64_t off = 0) noexcept
            : m_handle(handle), m_ec(ec), m_off(off)
        {
        }
        file_stream(const file_stream &) = delete;
        file_stream &operator=(const file_stream &) = delete;

        ~file_stream()
        {
            if (!::CloseHandle(m_handle))
            {
                if (m_ec)
                    *m_ec = windows_code();
            }
            else
            {
                clear_error(m_ec);
            }
        }

        void *native_handle() const noexcept { return m_handle; }

        mutable_buffer read(mutable_buffer buf, error_code_ptr ec)
            requires readable
        {
            const std::size_t count = transfer_count_(buf.size());
            if (count == 0) // nothing wanted, or nothing exists at the largest offset
            {
                clear_error(ec);
                return buf.first(0);
            }
            OVERLAPPED at = overlapped_at_(m_off);
            DWORD got = 0;
            if (!::ReadFile(m_handle, buf.data(), static_cast<DWORD>(count), &got, &at))
            {
                const DWORD code = ::GetLastError();
                if (code != ERROR_HANDLE_EOF) // the end of the file is an empty read
                {
                    set_error_or_throw(ec, windows_code(code));
                    return buf.first(0);
                }
                got = 0;
            }
            m_off += got;
            clear_error(ec);
            return buf.first(got);
        }

        const_buffer write(const_buffer buf, error_code_ptr ec)
            requires writable
        {
            if (buf.empty())
            {
                clear_error(ec);
                return buf;
            }
            const std::size_t count = transfer_count_(buf.size());
            if (count == 0)
            {
                set_error_or_throw(ec, std::errc::file_too_large);
                return buf;
            }
            OVERLAPPED at = overlapped_at_(m_off);
            DWORD put = 0;
            if (!::WriteFile(m_handle, buf.data(), static_cast<DWORD>(count), &put, &at))
            {
                set_error_or_throw(ec, windows_code());
                return buf;
            }
            m_off += put;
            clear_error(ec);
            return buf.last(buf.size() - put);
        }

        offset64_t offset(error_code_ptr ec) const noexcept
        {
            clear_error(ec);
            return m_off;
        }

        offset64_t seek(offset64_t off, error_code_ptr ec) noexcept
        {
            clear_error(ec);
            m_off = off;
            return m_off;
        }

        size64_t size(error_code_ptr ec) const
        {
            LARGE_INTEGER info;
            if (!::GetFileSizeEx(m_handle, &info))
            {
                set_error_or_throw(ec, windows_code());
                return unknown_size;
            }
            clear_error(ec);
            return static_cast<size64_t>(info.QuadPart);
        }

        bool is_eof(error_code_ptr ec) const
            requires readable
        {
            error_code size_ec;
            const size64_t end = size(&size_ec);
            if (size_ec)
            {
                set_error_or_throw(ec, size_ec);
                return true; // no data can be read
            }
            clear_error(ec);
            return std::cmp_greater_equal(m_off, end);
        }

        void sync(error_code_ptr ec)
            requires writable
        {
            if (!::FlushFileBuffers(m_handle))
                set_error_or_throw(ec, windows_code());
            else
                clear_error(ec);
        }

        size64_t truncate(size64_t new_size, error_code_ptr ec)
            requires writable
        {
            if (new_size > static_cast<size64_t>(std::numeric_limits<offset64_t>::max()))
            {
                set_error_or_throw(ec, std::errc::file_too_large);
            }
            else
            {
                FILE_END_OF_FILE_INFO info;
                info.EndOfFile.QuadPart = static_cast<LONGLONG>(new_size);
                if (!::SetFileInformationByHandle(m_handle, FileEndOfFileInfo, &info, sizeof(info)))
                {
                    set_error_or_throw(ec, windows_code());
                }
                else
                {
                    clear_error(ec);
                    return new_size;
                }
            }
            // the error is reported; the size is what the file has now
            error_code ignored;
            return size(&ignored);
        }

    private:
        static OVERLAPPED overlapped_at_(offset64_t off) noexcept
        {
            OVERLAPPED at{};
            at.Offset = static_cast<DWORD>(static_cast<std::uint64_t>(off));
            at.OffsetHigh = static_cast<DWORD>(static_cast<std::uint64_t>(off) >> 32);
            return at;
        }

        /// @return how much of `wanted` one call transfers at the current offset
        std::size_t transfer_count_(std::size_t wanted) const noexcept
        {
            const auto room = static_cast<size64_t>(std::numeric_limits<offset64_t>::max() - m_off);
            return static_cast<std::size_t>(std::min<size64_t>({wanted, max_transfer, room}));
        }

        HANDLE m_handle{INVALID_HANDLE_VALUE};
        error_code_ptr m_ec{nullptr};
        offset64_t m_off;
    };

    /// Opens `file`; `close_ec` is what the returned device reports its close through, and it is
    /// cleared if the open succeeds. The file is shared with every other opener, as on POSIX.
    /// @throws if the open failed and `open_ec` is null
    /// @return the device, or null if the open failed and `open_ec` is not null
    template <file_access Access>
    std::unique_ptr<file_stream<Access>> open_stream(const path &file, open_mode mode,
                                                     error_code_ptr close_ec,
                                                     error_code_ptr open_ec)
    {
        DWORD access = 0;
        if (Access != file_access::write)
            access |= GENERIC_READ;
        if (Access != file_access::read)
            access |= GENERIC_WRITE;
        DWORD disposition = OPEN_EXISTING;
        switch (mode)
        {
        case open_mode::existing:
            break;
        case open_mode::create:
            disposition = OPEN_ALWAYS;
            break;
        case open_mode::create_new:
            disposition = CREATE_NEW;
            break;
        case open_mode::empty:
            disposition = CREATE_ALWAYS;
            break;
        }

        // the path is in the message of the exception only: the caller of `make` has it
        const auto fail = [&](error_code code)
        {
            set_error_or_throw<io_error>(open_ec, code,
                                         open_ec ? std::string()
                                                 : "cannot open " +
                                                       std::string(std::string_view(file.str())));
            return nullptr;
        };

        error_code native_ec;
        const auto native = to_native(file, &native_ec);
        if (native_ec)
            return fail(native_ec);
        const HANDLE handle = ::CreateFileW(native.c_str(), access,
                                            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                            nullptr, disposition, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (handle == INVALID_HANDLE_VALUE)
            return fail(windows_code());
        clear_error(close_ec);
        try
        {
            return std::make_unique<file_stream<Access>>(handle, close_ec);
        }
        catch (...)
        {
            ::CloseHandle(handle);
            throw;
        }
    }

    /// Takes `handle` of the caller. The position it has is where the device starts, and a handle
    /// that is not of a disk file (a pipe, a console) is refused. `close_ec` is cleared on
    /// success; on any failure the handle is still the caller's.
    /// @throws if the handle is refused and `adopt_ec` is null
    /// @return the device, or null if the handle is refused and `adopt_ec` is not null
    template <file_access Access>
    std::unique_ptr<file_stream<Access>> adopt_stream(HANDLE handle, error_code_ptr close_ec,
                                                      error_code_ptr adopt_ec)
    {
        JIO_Expects_critical(handle != INVALID_HANDLE_VALUE && handle != nullptr);
        const auto fail = [&](error_code code)
        {
            set_error_or_throw<io_error>(adopt_ec, code,
                                         adopt_ec ? std::string() : "cannot take the handle");
            return nullptr;
        };
        if (::GetFileType(handle) != FILE_TYPE_DISK)
            return fail(std::make_error_code(std::errc::invalid_seek));
        LARGE_INTEGER position;
        if (!::SetFilePointerEx(handle, LARGE_INTEGER{}, &position, FILE_CURRENT))
            return fail(windows_code());
        auto device = std::make_unique<file_stream<Access>>(
            handle, close_ec, static_cast<offset64_t>(position.QuadPart));
        clear_error(close_ec);
        return device;
    }
} // namespace jio::detail
