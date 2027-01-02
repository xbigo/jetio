#pragma once

// The implementation of file_map.hpp: included by the header with JIO_HEADER_ONLY, otherwise
// by src/file_map.cpp only.

#include <jio/file_map.hpp>

#ifdef JIO_HEADER_ONLY
#define JIO_INLINE inline
#else
#define JIO_INLINE
#endif

#if defined(_WIN32)
#include <jio/detail/file_map_windows.ipp>
#else
#include <jio/detail/file_map_posix.ipp>
#endif

#include <utility>

namespace jio::detail
{
    JIO_INLINE mapping::mapping(mapping &&other) noexcept
        : m_base(std::exchange(other.m_base, nullptr)),
          m_length(std::exchange(other.m_length, 0)),
          m_data(std::exchange(other.m_data, nullptr)),
          m_size(std::exchange(other.m_size, 0))
    {
    }
    JIO_INLINE mapping &mapping::operator=(mapping &&other) noexcept
    {
        mapping old(std::move(*this));
        m_base = std::exchange(other.m_base, nullptr);
        m_length = std::exchange(other.m_length, 0);
        m_data = std::exchange(other.m_data, nullptr);
        m_size = std::exchange(other.m_size, 0);
        return *this;
    }

    /// The end of `rng` in a file of `total` bytes: what it says, or the end of the file if it is
    /// unknown. A file that grows may be mapped beyond its end.
    /// Reports errc::invalid_argument if the range is not in the file (or the file has no size),
    /// errc::value_too_large if its length does not fit in memory.
    /// @return false after an error
    JIO_INLINE bool map_end(size64_t total, offset64_range rng, bool may_grow, offset64_t &end,
                            error_code_ptr ec)
    {
        JIO_Expects(is_valid_range(rng));
        if (total == unknown_size || !std::in_range<offset64_t>(total))
        {
            set_error_or_throw(ec, std::errc::invalid_argument);
            return false;
        }
        end = rng.end == unknown_offset ? static_cast<offset64_t>(total) : rng.end;
        if (rng.begin > end || (!may_grow && std::cmp_greater(end, total)))
        {
            set_error_or_throw(ec, std::errc::invalid_argument);
            return false;
        }
        if (!in_size_t_range(end - rng.begin))
        {
            set_error_or_throw(ec, std::errc::value_too_large);
            return false;
        }
        return true;
    }

    template <typename File>
    file_rd_view map_rd(const File &file, offset64_range rng, error_code_ptr ec)
    {
        const size64_t total = file.size(ec);
        offset64_t end = 0;
        if (has_error(ec) || !map_end(total, rng, false, end, ec))
            return {};
        return file_rd_view(mapping::map(file.native_handle(), rng.begin,
                                         static_cast<std::size_t>(end - rng.begin), false, ec));
    }

    template <typename File>
    file_wr_view map_wr(File &file, offset64_range rng, error_code_ptr ec)
    {
        const size64_t total = file.size(ec);
        offset64_t end = 0;
        if (has_error(ec) || !map_end(total, rng, true, end, ec))
            return {};
        if (std::cmp_greater(end, total))
        {
            file.truncate(static_cast<size64_t>(end), ec);
            if (has_error(ec))
                return {};
        }
        return file_wr_view(mapping::map(file.native_handle(), rng.begin,
                                         static_cast<std::size_t>(end - rng.begin), true, ec));
    }
} // namespace jio::detail

namespace jio
{
    // file_rd_map

    JIO_INLINE file_rd_map::file_rd_map(const path &file, error_code_ptr close_ec)
        : m_file(file, close_ec)
    {
    }
    JIO_INLINE file_rd_map::file_rd_map(adopt_t, native_handle_type handle, error_code_ptr close_ec)
        : m_file(adopt, handle, close_ec)
    {
    }
    JIO_INLINE file_rd_map::file_rd_map(file_reader file) noexcept : m_file(std::move(file)) {}
    JIO_INLINE std::expected<file_rd_map, error_code> file_rd_map::make(const path &file,
                                                                        error_code_ptr close_ec)
    {
        auto opened = file_reader::make(file, close_ec);
        if (!opened)
            return std::unexpected(opened.error());
        return file_rd_map(std::move(*opened));
    }
    JIO_INLINE std::expected<file_rd_map, error_code> file_rd_map::make(adopt_t,
                                                                        native_handle_type handle,
                                                                        error_code_ptr close_ec)
    {
        auto opened = file_reader::make(adopt, handle, close_ec);
        if (!opened)
            return std::unexpected(opened.error());
        return file_rd_map(std::move(*opened));
    }
    JIO_INLINE file_rd_view file_rd_map::view_rd(offset64_range rng, error_code_ptr ec) const
    {
        return detail::map_rd(m_file, rng, ec);
    }
    JIO_INLINE size64_t file_rd_map::size(error_code_ptr ec) const
    {
        return m_file.size(ec);
    }
    JIO_INLINE native_handle_type file_rd_map::native_handle() const noexcept
    {
        return m_file.native_handle();
    }

    // file_wr_map

    JIO_INLINE file_wr_map::file_wr_map(const path &file, open_mode mode, error_code_ptr close_ec)
        : m_file(file, mode, close_ec)
    {
    }
    JIO_INLINE file_wr_map::file_wr_map(adopt_t, native_handle_type handle, error_code_ptr close_ec)
        : m_file(adopt, handle, close_ec)
    {
    }
    JIO_INLINE file_wr_map::file_wr_map(file_device file) noexcept : m_file(std::move(file)) {}
    JIO_INLINE std::expected<file_wr_map, error_code> file_wr_map::make(const path &file,
                                                                        open_mode mode,
                                                                        error_code_ptr close_ec)
    {
        auto opened = file_device::make(file, mode, close_ec);
        if (!opened)
            return std::unexpected(opened.error());
        return file_wr_map(std::move(*opened));
    }
    JIO_INLINE std::expected<file_wr_map, error_code> file_wr_map::make(adopt_t,
                                                                        native_handle_type handle,
                                                                        error_code_ptr close_ec)
    {
        auto opened = file_device::make(adopt, handle, close_ec);
        if (!opened)
            return std::unexpected(opened.error());
        return file_wr_map(std::move(*opened));
    }
    JIO_INLINE file_wr_view file_wr_map::view_wr(offset64_range rng, error_code_ptr ec)
    {
        return detail::map_wr(m_file, rng, ec);
    }
    JIO_INLINE size64_t file_wr_map::size(error_code_ptr ec) const
    {
        return m_file.size(ec);
    }
    JIO_INLINE void file_wr_map::sync(error_code_ptr ec)
    {
        m_file.sync(ec);
    }
    JIO_INLINE size64_t file_wr_map::truncate(size64_t new_size, error_code_ptr ec)
    {
        return m_file.truncate(new_size, ec);
    }
    JIO_INLINE native_handle_type file_wr_map::native_handle() const noexcept
    {
        return m_file.native_handle();
    }

    // file_map

    JIO_INLINE file_map::file_map(const path &file, open_mode mode, error_code_ptr close_ec)
        : m_file(file, mode, close_ec)
    {
    }
    JIO_INLINE file_map::file_map(adopt_t, native_handle_type handle, error_code_ptr close_ec)
        : m_file(adopt, handle, close_ec)
    {
    }
    JIO_INLINE file_map::file_map(file_device file) noexcept : m_file(std::move(file)) {}
    JIO_INLINE std::expected<file_map, error_code> file_map::make(const path &file, open_mode mode,
                                                                  error_code_ptr close_ec)
    {
        auto opened = file_device::make(file, mode, close_ec);
        if (!opened)
            return std::unexpected(opened.error());
        return file_map(std::move(*opened));
    }
    JIO_INLINE std::expected<file_map, error_code> file_map::make(adopt_t,
                                                                  native_handle_type handle,
                                                                  error_code_ptr close_ec)
    {
        auto opened = file_device::make(adopt, handle, close_ec);
        if (!opened)
            return std::unexpected(opened.error());
        return file_map(std::move(*opened));
    }
    JIO_INLINE file_rd_view file_map::view_rd(offset64_range rng, error_code_ptr ec) const
    {
        return detail::map_rd(m_file, rng, ec);
    }
    JIO_INLINE file_wr_view file_map::view_wr(offset64_range rng, error_code_ptr ec)
    {
        return detail::map_wr(m_file, rng, ec);
    }
    JIO_INLINE size64_t file_map::size(error_code_ptr ec) const
    {
        return m_file.size(ec);
    }
    JIO_INLINE void file_map::sync(error_code_ptr ec)
    {
        m_file.sync(ec);
    }
    JIO_INLINE size64_t file_map::truncate(size64_t new_size, error_code_ptr ec)
    {
        return m_file.truncate(new_size, ec);
    }
    JIO_INLINE native_handle_type file_map::native_handle() const noexcept
    {
        return m_file.native_handle();
    }
} // namespace jio

#undef JIO_INLINE
