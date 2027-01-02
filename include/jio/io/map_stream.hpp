#pragma once

// The other direction of cache_view.hpp: a map as a device with an offset, which reads and
// writes by copying through the views of the map.
//
//   map_reader  a read_map as a reader: each read is the copy of a view of the next bytes
//   map_writer  a write_map as a writer: each write is the copy into a view of the next bytes
//
// They refer to the map and do not own it, as every adaptor does, and keep an own offset, which
// may lie beyond the end of the data (nothing is read there). The map is not used by others
// meanwhile. What the map cannot do, its own views report: a write beyond the end of a map that
// cannot grow is an error of view_wr, with no progress.

#include <jio/io/algorithm.hpp>
#include <jio/iocore.hpp>

#include <algorithm>
#include <cstddef>
#include <system_error>

namespace jio
{
    /// Reads a read_map from an offset that starts at 0.
    /// Provides [ reader, is_eofer, sequence, forward_access, random_access, sizer ].
    template <typename Map>
        requires read_map<Map &>
    class map_reader
    {
    public:
        explicit map_reader(Map &map) noexcept : m_map(map) {}

        /// Nothing to do on destruction: does nothing, and the object stays usable.
        void close(error_code_ptr ec = nullptr) noexcept { clear_error(ec); }

        Map &underlying() noexcept { return m_map; }
        const Map &underlying() const noexcept { return m_map; }

        offset64_t offset(error_code_ptr ec = nullptr) const noexcept
        {
            clear_error(ec);
            return m_pos;
        }
        offset64_t seek(offset64_t off, error_code_ptr ec = nullptr) noexcept
        {
            clear_error(ec);
            return m_pos = off;
        }
        offset64_t seek_forward(offset64_t off, error_code_ptr ec = nullptr) noexcept
        {
            return seek(off, ec);
        }
        size64_t size(error_code_ptr ec = nullptr) const { return jio::size(m_map, ec); }

        bool is_eof(error_code_ptr ec = nullptr) const
        {
            const size64_t total = size(ec);
            return !has_error(ec) && left_(total) == 0;
        }

        mutable_buffer read(mutable_buffer buf, error_code_ptr ec = nullptr)
        {
            const size64_t total = size(ec);
            if (has_error(ec))
                return buf.first(0);
            const auto count =
                static_cast<std::size_t>(std::min<size64_t>(buf.size(), left_(total)));
            if (count == 0)
                return buf.first(0);
            const auto view =
                jio::view_rd(m_map, {m_pos, m_pos + static_cast<offset64_t>(count)}, ec);
            if (has_error(ec))
                return buf.first(0);
            const const_buffer data = jio::address(view);
            std::ranges::copy(data, buf.begin());
            m_pos += static_cast<offset64_t>(data.size());
            return buf.first(data.size());
        }

    private:
        /// @return the bytes from the offset to the end of the data, at most up to the largest
        /// offset
        size64_t left_(size64_t total) const noexcept
        {
            const auto pos = static_cast<size64_t>(m_pos);
            const size64_t limit = std::min(total, static_cast<size64_t>(unknown_offset));
            return pos >= limit ? 0 : limit - pos;
        }

        Map &m_map;
        offset64_t m_pos = 0;
    };

    /// Writes a write_map from an offset that starts at 0. The map grows if it can.
    /// Provides [ writer, sequence, forward_access, random_access, sizer ] and [ syncer,
    /// truncater ] as the map provides them.
    template <typename Map>
        requires write_map<Map &>
    class map_writer
    {
    public:
        explicit map_writer(Map &map) noexcept : m_map(map) {}

        /// Nothing to do on destruction: does nothing, and the object stays usable.
        void close(error_code_ptr ec = nullptr) noexcept { clear_error(ec); }

        Map &underlying() noexcept { return m_map; }
        const Map &underlying() const noexcept { return m_map; }

        offset64_t offset(error_code_ptr ec = nullptr) const noexcept
        {
            clear_error(ec);
            return m_pos;
        }
        offset64_t seek(offset64_t off, error_code_ptr ec = nullptr) noexcept
        {
            clear_error(ec);
            return m_pos = off;
        }
        offset64_t seek_forward(offset64_t off, error_code_ptr ec = nullptr) noexcept
        {
            return seek(off, ec);
        }
        size64_t size(error_code_ptr ec = nullptr) const { return jio::size(m_map, ec); }

        void sync(error_code_ptr ec = nullptr)
            requires syncer<Map &>
        {
            jio::sync(m_map, ec);
        }
        size64_t truncate(size64_t new_size, error_code_ptr ec = nullptr)
            requires truncater<Map &>
        {
            return jio::truncate(m_map, new_size, ec);
        }

        /// A write at the largest offset reports errc::file_too_large, as the null device does.
        const_buffer write(const_buffer buf, error_code_ptr ec = nullptr)
        {
            if (buf.empty())
            {
                clear_error(ec);
                return buf;
            }
            const size64_t room =
                static_cast<size64_t>(unknown_offset) - static_cast<size64_t>(m_pos);
            const auto count = static_cast<std::size_t>(std::min<size64_t>(buf.size(), room));
            if (count == 0)
            {
                set_error_or_throw(ec, std::errc::file_too_large);
                return buf;
            }
            auto view = jio::view_wr(m_map, {m_pos, m_pos + static_cast<offset64_t>(count)}, ec);
            if (has_error(ec))
                return buf;
            const mutable_buffer room_bytes = jio::address(view);
            std::ranges::copy(buf.first(count), room_bytes.begin());
            detail::close_view(view, ec);
            if (has_error(ec))
                return buf;
            m_pos += static_cast<offset64_t>(count);
            return buf.last(buf.size() - count);
        }

    private:
        Map &m_map;
        offset64_t m_pos = 0;
    };
} // namespace jio
