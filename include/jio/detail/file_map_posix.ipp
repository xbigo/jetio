#pragma once

// The mapping on POSIX, see file_map.ipp.

#include <jio/detail/native_posix.ipp>
#include <jio/file_map.hpp>

#include <sys/mman.h>
#include <unistd.h>

#include <cstddef>
#include <limits>
#include <utility>

namespace jio::detail
{
    JIO_INLINE mapping mapping::map(native_handle_type handle, offset64_t begin, std::size_t length,
                                    bool writable, error_code_ptr ec)
    {
        if (length == 0)
        {
            clear_error(ec);
            return {};
        }
        const auto granularity = static_cast<offset64_t>(::sysconf(_SC_PAGESIZE));
        const offset64_t from = begin - begin % granularity;
        const auto before = static_cast<std::size_t>(begin - from);
        if (length > std::numeric_limits<std::size_t>::max() - before)
        {
            set_error_or_throw(ec, std::errc::value_too_large);
            return {};
        }
        const int protection = writable ? PROT_READ | PROT_WRITE : PROT_READ;
        void *base = ::mmap(nullptr, before + length, protection, MAP_SHARED, handle,
                            static_cast<off_t>(from));
        if (base == MAP_FAILED)
        {
            set_error_or_throw(ec, errno_code());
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
            ::munmap(m_base, m_length);
    }
} // namespace jio::detail
