#pragma once

// Devices over memory.
//
// A memory_device works on a "represent": the bytes plus the current position. A represent is
// a type that has either the members `data` and `pos`, or the accessors `data()` and `pos()`
// with `pos(size_t)` as setter. `data` is a contiguous range of std::byte.
//   vector_buffer_represent   owns a growable std::vector<std::byte>
//   vector_ref_represent      refers to a growable std::vector<std::byte> of the caller
//   mutable_buffer_represent  a buffer of the caller, fixed-size writable memory
//   const_buffer_represent    a buffer of the caller, fixed-size read-only memory

#include <jio/iocore.hpp>
#include <jio/std/checked.hpp>

#include <algorithm>
#include <concepts>
#include <cstddef>
#include <limits>
#include <new>
#include <ranges>
#include <stdexcept>
#include <system_error>
#include <type_traits>
#include <utility>
#include <vector>

namespace jio
{
    /// Read-only view of a part of a memory device. Valid until the device is modified,
    /// moved or destroyed.
    class buffer_rd_view
    {
    public:
        /// Nothing to do on destruction: does nothing, and the object stays usable.
        void close(error_code_ptr ec = nullptr) noexcept { clear_error(ec); }
        constexpr const_buffer address() const noexcept { return m_data; }
        constexpr buffer_rd_view() noexcept = default;
        constexpr explicit buffer_rd_view(const_buffer data) noexcept : m_data(data) {}

    private:
        const_buffer m_data;
    };

    /// Writable view of a part of a memory device. Valid until the device is resized, moved
    /// or destroyed.
    class buffer_wr_view
    {
    public:
        /// Nothing to do on destruction: does nothing, and the object stays usable.
        void close(error_code_ptr ec = nullptr) noexcept { clear_error(ec); }
        constexpr mutable_buffer address() const noexcept { return m_data; }
        constexpr buffer_wr_view() noexcept = default;
        constexpr explicit buffer_wr_view(mutable_buffer data) noexcept : m_data(data) {}

    private:
        mutable_buffer m_data;
    };

    namespace detail
    {
        template <typename Rep>
        concept member_represent = requires(Rep &rep, std::size_t p) {
            rep.data;
            { rep.pos } -> std::convertible_to<std::size_t>;
            rep.pos = p;
        };

        template <typename Rep>
        concept accessor_represent = requires(Rep &rep, std::size_t p) {
            rep.data();
            { rep.pos() } -> std::convertible_to<std::size_t>;
            rep.pos(p);
        };

        template <typename Rep> constexpr decltype(auto) represent_data(Rep &rep) noexcept
        {
            if constexpr (accessor_represent<std::remove_const_t<Rep>>)
                return (rep.data());
            else
                return (rep.data);
        }

        template <typename Rep> constexpr std::size_t represent_pos(const Rep &rep) noexcept
        {
            if constexpr (accessor_represent<std::remove_const_t<Rep>>)
                return static_cast<std::size_t>(rep.pos());
            else
                return static_cast<std::size_t>(rep.pos);
        }

        template <typename Rep> constexpr void set_represent_pos(Rep &rep, std::size_t p) noexcept
        {
            if constexpr (accessor_represent<std::remove_const_t<Rep>>)
                rep.pos(p);
            else
                rep.pos = p;
        }

        template <typename Range>
        concept byte_range =
            std::ranges::contiguous_range<Range> && std::ranges::sized_range<Range> &&
            std::same_as<std::remove_cv_t<std::ranges::range_value_t<Range>>, std::byte>;
    } // namespace detail

    /// The represent can be read: it has data and pos, data is a contiguous range of bytes.
    template <typename Rep>
    concept read_represent = (detail::member_represent<std::remove_cvref_t<Rep>> ||
                              detail::accessor_represent<std::remove_cvref_t<Rep>>) &&
                             detail::byte_range<decltype(detail::represent_data(
                                 std::declval<const std::remove_cvref_t<Rep> &>()))>;

    /// The represent can be written: the bytes are not const.
    template <typename Rep>
    concept write_represent =
        read_represent<Rep> &&
        std::ranges::output_range<decltype(detail::represent_data(
                                      std::declval<std::remove_cvref_t<Rep> &>())),
                                  std::byte>;

    /// The represent can change its size.
    template <typename Rep>
    concept truncatable_represent =
        write_represent<Rep> && requires(std::remove_cvref_t<Rep> &rep, std::size_t new_size) {
            detail::represent_data(rep).resize(new_size, {});
        };

    struct const_buffer_represent
    {
        const_buffer data;
        std::size_t pos{0};
    };

    struct mutable_buffer_represent
    {
        mutable_buffer data;
        std::size_t pos{0};
    };

    struct vector_buffer_represent
    {
        std::vector<std::byte> data;
        std::size_t pos{0};
    };

    struct vector_ref_represent
    {
        std::vector<std::byte> &data;
        std::size_t &pos;
    };

    /// A device over memory: [ sequence, random_access, forward_access ] [ reader, is_eofer, sizer,
    /// read_map ] and, depending on the represent, [ writer, syncer, write_map ] and [ truncater ].
    ///
    /// Invariant: none beyond the validity of the represent. The offset may be beyond the end.
    ///
    /// Errors (besides contract violations) are all reported as described in error.hpp:
    ///   errc::value_too_large    a size or offset does not fit in std::size_t
    ///   errc::invalid_argument   a view lies beyond the end of the data
    ///   errc::no_space_on_device the data cannot grow and the write does not fit
    ///   errc::not_enough_memory  growing the data failed
    ///
    /// Exception safety: every operation gives the strong guarantee, except write, which
    /// stores what fits in a fixed-size represent before it reports errc::no_space_on_device.
    template <read_represent Represent = vector_buffer_represent> class memory_device
    {
    public:
        /// Nothing to do on destruction: does nothing, and the object stays usable.
        void close(error_code_ptr ec = nullptr) noexcept { clear_error(ec); }
        explicit memory_device(Represent rep = {}) noexcept(
            std::is_nothrow_move_constructible_v<Represent>)
            : m_rep(std::move(rep))
        {
        }

        /// @return the current offset
        offset64_t offset(error_code_ptr ec = nullptr) const noexcept
        {
            clear_error(ec);
            return static_cast<offset64_t>(pos_());
        }

        /// @return true if the offset is at or beyond the end of the data
        bool is_eof(error_code_ptr ec = nullptr) const noexcept
        {
            clear_error(ec);
            return pos_() >= data_size_();
        }

        /// @return the size of the data
        size64_t size(error_code_ptr ec = nullptr) const noexcept
        {
            clear_error(ec);
            return data_size_();
        }

        /// Moves the offset; it may be moved beyond the end.
        /// @return `off`. Reports errc::value_too_large, and returns the unchanged offset, if
        ///         `off` does not fit in std::size_t.
        /// @post on success offset() == off
        offset64_t seek(offset64_t off, error_code_ptr ec = nullptr)
        {
            if (!in_size_t_range(off))
            {
                set_error_or_throw(ec, std::errc::value_too_large);
                return static_cast<offset64_t>(pos_());
            }
            clear_error(ec);
            detail::set_represent_pos(m_rep, offset_to_size_t(off));
            JIO_Ensures(std::cmp_equal(pos_(), off));
            return off;
        }

        /// Moves the offset forward, see seek.
        /// @pre off >= offset()
        offset64_t seek_forward(offset64_t off, error_code_ptr ec = nullptr)
        {
            JIO_Expects(std::cmp_greater_equal(off, pos_()));
            return seek(off, ec);
        }

        /// Copies the data at the offset into buf; never fails.
        /// @return the part of buf that was filled
        /// @post result.size() == min(buf.size(), offset_before < size() ? size() - offset_before :
        /// 0)
        /// @post offset() == offset_before + result.size()
        mutable_buffer read(mutable_buffer buf, error_code_ptr ec = nullptr)
        {
            clear_error(ec);
            const std::size_t old_pos = pos_();
            const std::size_t old_size = data_size_();
            const std::size_t count =
                std::min(old_pos < old_size ? old_size - old_pos : std::size_t{0}, buf.size());
            if (count != 0)
                std::copy_n(read_data_() + old_pos, count, buf.begin());
            detail::set_represent_pos(m_rep, old_pos + count);

            const mutable_buffer result = buf.first(count);
            JIO_Ensures(pos_() == old_pos + result.size());
            JIO_Ensures(result.size() == buf.size() || pos_() >= data_size_());
            return result;
        }

        /// Gives the bytes in `h` without copying.
        /// @pre is_valid_range(h)
        /// @return the view. The end of `h` is the end of the data if it is unknown_offset.
        ///         Reports errc::invalid_argument, and returns an empty view, if `h` lies
        ///         beyond the end of the data.
        /// @post on success view.address().size() == range_size(h) (end known)
        buffer_rd_view view_rd(offset64_range h, error_code_ptr ec = nullptr) const
        {
            JIO_Expects_critical(is_valid_range(h));
            const std::size_t data_size = data_size_();
            const offset64_t end =
                h.end == unknown_offset ? static_cast<offset64_t>(data_size) : h.end;
            if (std::cmp_greater(end, data_size) || h.begin > end)
            {
                set_error_or_throw(ec, std::errc::invalid_argument);
                return buffer_rd_view();
            }
            clear_error(ec);
            const buffer_rd_view result(const_buffer(read_data_() + offset_to_size_t(h.begin),
                                                     offset_to_size_t(end - h.begin)));
            JIO_Ensures(result.address().size() == static_cast<size64_t>(end - h.begin));
            return result;
        }

        /// Writes buf at the offset. The data grows if the represent can, the gap between the
        /// old end and the offset reads as zero. Writing nothing changes nothing.
        /// @pre buf does not lie in the data of the device (growing may move it)
        /// @return the part of buf that was not written: empty on success. Reports
        ///         errc::no_space_on_device if the data cannot grow, after writing the part
        ///         that fits. Reports errc::value_too_large if the end of the write does not
        ///         fit in std::size_t, and errc::not_enough_memory if growing failed, both
        ///         without having written anything.
        /// @post offset() == offset_before + (buf.size() - result.size())
        const_buffer write(const_buffer buf, error_code_ptr ec = nullptr)
            requires write_represent<Represent>
        {
            if (buf.empty())
            {
                clear_error(ec);
                return buf;
            }

            const std::size_t old_pos = pos_();
            const std::size_t data_size = data_size_();
            const auto end = checked_add(old_pos, buf.size());
            if (!end)
            {
                set_error_or_throw(ec, end.error());
                return buf;
            }
            const std::size_t new_pos = *end;

            std::size_t writable = buf.size();
            if (new_pos > data_size)
            {
                if constexpr (truncatable_represent<Represent>)
                {
                    if (!resize_data_(new_pos, ec))
                        return buf;
                }
                else
                {
                    writable = old_pos < data_size ? data_size - old_pos : std::size_t{0};
                }
            }

            if (writable != 0)
                std::copy_n(buf.begin(), writable, write_data_() + old_pos);
            detail::set_represent_pos(m_rep, old_pos + writable);

            const const_buffer result = buf.last(buf.size() - writable);
            if (result.empty())
                clear_error(ec);
            else
                set_error_or_throw(ec, std::errc::no_space_on_device);
            JIO_Ensures(pos_() == old_pos + (buf.size() - result.size()));
            return result;
        }

        /// Gives writable access to the bytes in `h`. The data grows to fit the end of `h` if
        /// the represent can.
        /// @pre is_valid_range(h)
        /// @return the view. The end of `h` is the end of the data if it is unknown_offset.
        ///         Reports errc::invalid_argument if the begin of `h` is beyond the end of the
        ///         data, errc::no_space_on_device if the data cannot grow, errc::value_too_large
        ///         and errc::not_enough_memory like write. An empty view is returned on error.
        /// @post on success view.address().size() == range_size(h) (end known)
        buffer_wr_view view_wr(offset64_range h, error_code_ptr ec = nullptr)
            requires write_represent<Represent>
        {
            JIO_Expects_critical(is_valid_range(h));
            const std::size_t old_size = data_size_();
            const offset64_t end =
                h.end == unknown_offset ? static_cast<offset64_t>(old_size) : h.end;
            if (h.begin > end)
            {
                set_error_or_throw(ec, std::errc::invalid_argument);
                return buffer_wr_view();
            }
            if (!in_size_t_range(end))
            {
                set_error_or_throw(ec, std::errc::value_too_large);
                return buffer_wr_view();
            }
            if (std::cmp_greater(end, old_size))
            {
                if constexpr (truncatable_represent<Represent>)
                {
                    if (!resize_data_(offset_to_size_t(end), ec))
                        return buffer_wr_view();
                }
                else
                {
                    set_error_or_throw(ec, std::errc::no_space_on_device);
                    return buffer_wr_view();
                }
            }
            clear_error(ec);
            const buffer_wr_view result(mutable_buffer(write_data_() + offset_to_size_t(h.begin),
                                                       offset_to_size_t(end - h.begin)));
            JIO_Ensures(result.address().size() == static_cast<size64_t>(end - h.begin));
            return result;
        }

        /// Nothing to flush.
        void sync(error_code_ptr ec = nullptr)
            requires write_represent<Represent>
        {
            clear_error(ec);
        }

        /// Sets the size of the data. New space is zero; the offset is not changed.
        /// @return `new_size`. Reports errc::value_too_large if it does not fit in
        ///         std::size_t, errc::not_enough_memory if growing failed; the size is
        ///         unchanged then, and the current size is returned.
        /// @post on success size() == new_size
        size64_t truncate(size64_t new_size, error_code_ptr ec = nullptr)
            requires truncatable_represent<Represent>
        {
            if (!in_size_t_range(new_size))
            {
                set_error_or_throw(ec, std::errc::value_too_large);
                return data_size_();
            }
            if (!resize_data_(to_size_t(new_size), ec))
                return data_size_();
            clear_error(ec);
            JIO_Ensures(data_size_() == new_size);
            return new_size;
        }

        /// Access to the represent. Changing it changes the device.
        Represent &underlying() noexcept { return m_rep; }
        const Represent &underlying() const noexcept { return m_rep; }

    private:
        std::size_t pos_() const noexcept { return detail::represent_pos(m_rep); }

        std::size_t data_size_() const noexcept
        {
            return static_cast<std::size_t>(std::ranges::size(detail::represent_data(m_rep)));
        }

        const std::byte *read_data_() const noexcept
        {
            return std::ranges::data(detail::represent_data(m_rep));
        }

        std::byte *write_data_() noexcept
            requires write_represent<Represent>
        {
            return std::ranges::data(detail::represent_data(m_rep));
        }

        // The one place that turns exceptions into errors: containers report failure to grow by
        // throwing, the device reports it as described in error.hpp. A failed resize leaves the
        // data unchanged.
        bool resize_data_(std::size_t new_size, error_code_ptr ec)
            requires truncatable_represent<Represent>
        {
            try
            {
                // {} for GCC 15, which warns falsely (-Warray-bounds) about vector::resize(n)
                detail::represent_data(m_rep).resize(new_size, {});
            }
            catch (const std::bad_alloc &)
            {
                set_error_or_throw(ec, std::errc::not_enough_memory);
                return false;
            }
            catch (const std::length_error &)
            {
                set_error_or_throw(ec, std::errc::value_too_large);
                return false;
            }
            return true;
        }

        Represent m_rep;
    };
} // namespace jio
