#pragma once

// What the streams of POSIX share: file_stream_posix.ipp and sequence_stream_posix.ipp.

#include <jio/error.hpp>

#include <cerrno>
#include <cstddef>
#include <system_error>

namespace jio::detail
{
    /// The most that one call transfers, so the count fits every platform's limit; a read or a
    /// write may be short anyway.
    inline constexpr std::size_t max_transfer = std::size_t{1} << 30;

    inline error_code errno_code() noexcept
    {
        return error_code(errno, std::generic_category());
    }

    template <typename Call> auto retry_on_eintr(Call call)
    {
        auto result = call();
        while (result == -1 && errno == EINTR)
            result = call();
        return result;
    }
} // namespace jio::detail
