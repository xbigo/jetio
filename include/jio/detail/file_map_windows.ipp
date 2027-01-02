#pragma once

// The mapping on Windows, see file_map.ipp. The section that the mapping needs is made for the
// view and closed when the view is made: the view keeps it alive.

#include <jio/detail/native_windows.ipp>
#include <jio/file_map.hpp>

#include <cstddef>
#include <cstdint>
#include <limits>
#include <utility>

namespace jio::detail
{
    JIO_INLINE mapping mapping::map(native_handle_type handle, offset64_t begin,
                                    std::size_t length, bool writable, error_code_ptr ec)
    {
        if (length == 0)
        {
            clear_error(ec);
            return {};
        }
        SYSTEM_INFO system;
        ::GetSystemInfo(&system);
        const auto granularity = static_cast<offset64_t>(system.dwAllocationGranularity);
        const offset64_t from = begin - begin % granularity;
        const auto before = static_cast<std::size_t>(begin - from);
        if (length > std::numeric_limits<std::size_t>::max() - before)
        {
            set_error_or_throw(ec, std::errc::value_too_large);
            return {};
        }
        // size 0: the section is as long as the file
        const HANDLE section = ::CreateFileMappingW(
            handle, nullptr, writable ? PAGE_READWRITE : PAGE_READONLY, 0, 0, nullptr);
        if (section == nullptr)
        {
            set_error_or_throw(ec, windows_code());
            return {};
        }
        const auto offset = static_cast<std::uint64_t>(from);
        void *base = ::MapViewOfFile(section, writable ? FILE_MAP_WRITE : FILE_MAP_READ,
                                     static_cast<DWORD>(offset >> 32), static_cast<DWORD>(offset),
                                     before + length);
        const DWORD code = ::GetLastError();
        ::CloseHandle(section);
        if (base == nullptr)
        {
            set_error_or_throw(ec, windows_code(code));
            return {};
        }
        clear_error(ec);
        mapping result;
        result.m_base = base;
        result.m_length = before + length;
        result.m_data = static_cast<std::byte *>(base) + before;
        result.m_size = length;
        return result;
    }

    JIO_INLINE mapping::~mapping()
    {
        if (m_base)
            ::UnmapViewOfFile(m_base);
    }
} // namespace jio::detail
