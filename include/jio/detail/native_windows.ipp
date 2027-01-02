#pragma once

// What the streams of Windows share: file_stream_windows.ipp and sequence_stream_windows.ipp.

#include <jio/error.hpp>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <cstddef>
#include <system_error>

namespace jio::detail
{
    /// The most that one call transfers: a DWORD holds it; a read or a write may be short anyway.
    inline constexpr std::size_t max_transfer = std::size_t{1} << 30;

    inline error_code windows_code(DWORD code = ::GetLastError()) noexcept
    {
        return error_code(static_cast<int>(code), std::system_category());
    }
} // namespace jio::detail
