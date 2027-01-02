#pragma once

// The mapping on Windows, see file_map.ipp. The section that the mapping needs is made for the
// view and closed when the view is made: the view keeps it alive.

#include <jio/io/detail/native_windows.ipp>
#include <jio/io/file_map.hpp>
#include <jio/std/arithmetic.hpp>

#include <cstddef>
#include <cstdint>
#include <limits>
#include <utility>

namespace jio::detail
{
    JIO_INLINE mapping mapping::map(native_handle_type handle, offset64_range rng, bool writable,
                                    error_code_ptr ec)
    {
        JIO_Expects(rng.end != unknown_offset && is_valid_range(rng));
        const auto length = to_size_t(range_size(rng));
        if (length == 0)
        {
            clear_error(ec);
            return {};
        }
        SYSTEM_INFO info;
        ::GetSystemInfo(&info);
        const auto granularity = static_cast<offset64_t>(info.dwAllocationGranularity);
        const offset64_t from = rng.begin - rng.begin % granularity;
        const auto before = static_cast<std::size_t>(rng.begin - from);
        // what the system maps: the bytes, and what precedes them
        const auto mapped = checked_add(before, length);
        if (!mapped)
        {
            set_error_or_throw(ec, mapped.error());
            return {};
        }
        const std::size_t total = *mapped;
        // size 0: the section is as long as the file
        const HANDLE section = ::CreateFileMappingW(
            handle, nullptr, writable ? PAGE_READWRITE : PAGE_READONLY, 0, 0, nullptr);
        if (section == nullptr)
        {
            set_error_or_throw(ec, windows_code());
            return {};
        }
        const auto position = static_cast<std::uint64_t>(from);
        void *base = ::MapViewOfFile(section, writable ? FILE_MAP_WRITE : FILE_MAP_READ,
                                     static_cast<DWORD>(position >> 32),
                                     static_cast<DWORD>(position), total);
        const DWORD code = ::GetLastError();
        ::CloseHandle(section);
        if (base == nullptr)
        {
            set_error_or_throw(ec, windows_code(code));
            return {};
        }
        clear_error(ec);
        mapping result;
        result.m_bytes = {static_cast<std::byte *>(base) + before, length};
        result.m_before = before;
        return result;
    }

    JIO_INLINE mapping::~mapping()
    {
        if (!m_bytes.empty())
            ::UnmapViewOfFile(m_bytes.data() - m_before);
    }
} // namespace jio::detail
