#pragma once

// The file streams on Windows, see file_stream.ipp. A handle has one operator, the device: the
// offset is the file pointer of the handle, and the calls are synchronous (the handle is not
// overlapped, so they give no OVERLAPPED).

#include <jio/io/detail/native_windows.ipp>
#include <jio/io/file_stream.hpp>
#include <jio/path/native.hpp>

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <limits>
#include <memory>
#include <string>
#include <system_error>
#include <utility>

namespace jio::detail
{
    template <file_access Access> class file_stream
    {
    public:
        static constexpr bool readable = Access != file_access::write;
        static constexpr bool writable = Access != file_access::read;

        /// Takes the open file `handle`. The destructor reports through `ec`, which may be null.
        explicit file_stream(HANDLE handle) noexcept : m_handle(handle) {}
        file_stream(const file_stream &) = delete;
        file_stream &operator=(const file_stream &) = delete;

        ~file_stream()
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
                if (code != ERROR_HANDLE_EOF) // the end of the file is an empty read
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

        offset64_t offset(error_code_ptr ec) const
        {
            LARGE_INTEGER position;
            if (!::SetFilePointerEx(m_handle, LARGE_INTEGER{}, &position, FILE_CURRENT))
            {
                set_error_or_throw(ec, windows_code());
                return 0;
            }
            clear_error(ec);
            return static_cast<offset64_t>(position.QuadPart);
        }

        /// @return the offset afterwards; on an error the unchanged offset
        offset64_t seek(offset64_t off, error_code_ptr ec)
        {
            LARGE_INTEGER to;
            to.QuadPart = off;
            LARGE_INTEGER position;
            if (!::SetFilePointerEx(m_handle, to, &position, FILE_BEGIN))
            {
                set_error_or_throw(ec, windows_code());
                error_code ignored;
                return offset(&ignored);
            }
            clear_error(ec);
            return static_cast<offset64_t>(position.QuadPart);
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
        HANDLE m_handle{INVALID_HANDLE_VALUE};
    };

    /// Opens `file`. The file is shared with every other opener, as on POSIX.
    /// @throws if the open failed and `open_ec` is null
    /// @return the device, or null if the open failed and `open_ec` is not null
    template <file_access Access>
    std::unique_ptr<file_stream<Access>> open_stream(const path &file, open_mode mode,
                                                     open_flags flags, error_code_ptr open_ec)
    {
        DWORD access = 0;
        if (Access != file_access::write)
            access |= GENERIC_READ;
        if (Access != file_access::read)
            access |= GENERIC_WRITE;
        DWORD attributes = FILE_ATTRIBUTE_NORMAL;
        if (has_flag(flags, open_flags::remove_on_close))
        {
            access |= DELETE; // the system removes the file when the last handle is closed
            attributes |= FILE_FLAG_DELETE_ON_CLOSE;
        }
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
        if (has_flag(flags, open_flags::create_parent_dir) && mode != open_mode::existing)
        {
            const auto parent = std::filesystem::path(native).parent_path();
            std::error_code dir_ec;
            if (!parent.empty())
                std::filesystem::create_directories(parent, dir_ec);
            if (dir_ec)
                return fail(dir_ec);
        }
        const HANDLE handle = ::CreateFileW(native.c_str(), access,
                                            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                            nullptr, disposition, attributes, nullptr);
        if (handle == INVALID_HANDLE_VALUE)
            return fail(windows_code());
        try
        {
            return std::make_unique<file_stream<Access>>(handle);
        }
        catch (...)
        {
            ::CloseHandle(handle);
            throw;
        }
    }

    /// Takes `handle` of the caller. A handle that is not of a disk file (a pipe, a console) is
    /// refused. On any failure the handle is still the caller's.
    /// @throws if the handle is refused and `adopt_ec` is null
    /// @return the device, or null if the handle is refused and `adopt_ec` is not null
    template <file_access Access>
    std::unique_ptr<file_stream<Access>> adopt_stream(HANDLE handle, error_code_ptr adopt_ec)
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
        auto device = std::make_unique<file_stream<Access>>(handle);
        return device;
    }
} // namespace jio::detail
