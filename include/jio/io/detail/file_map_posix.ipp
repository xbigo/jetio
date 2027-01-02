#pragma once

// The mapping on POSIX, see file_map.ipp.

#include <jio/io/detail/native_posix.ipp>
#include <jio/io/file_map.hpp>
#include <jio/std/arithmetic.hpp>

#include <sys/mman.h>
#include <unistd.h>

#include <cstddef>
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
        const auto granularity = static_cast<offset64_t>(::sysconf(_SC_PAGESIZE));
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
        const int protection = writable ? PROT_READ | PROT_WRITE : PROT_READ;
        void *base =
            ::mmap(nullptr, total, protection, MAP_SHARED, handle, static_cast<off_t>(from));
        if (base == MAP_FAILED)
        {
            set_error_or_throw(ec, errno_code());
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
            ::munmap(m_bytes.data() - m_before, m_before + m_bytes.size());
    }
} // namespace jio::detail
