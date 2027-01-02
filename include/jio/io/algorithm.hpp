#pragma once

// Algorithms on devices, written with the protocol of iocore.hpp only.
//
//   read_full   reads until a buffer is full
//   write_all   writes a whole buffer
//   copy        copies the data of a source to a destination
//   copy_n      copies a number of bytes
//
// A copy goes from the begin of the source to the begin of the destination, until the source
// has no more data or the destination cannot take more (an error). A range of either is not
// a matter of `copy`: a `sub_device` or a view of the part makes one. A source that is a
// read_map is copied through its views (from offset 0), any other reader is read from where it
// is; the same for the destination, a write_map or a writer. So `copy` is a matrix of four,
// and a device that has both interfaces is used as a map, which saves a copy of the bytes.
// `copy` gives the number of bytes that were copied, which is less than the source has only
// after an error. A copy does not start again after a failure: what was read from a reader and
// not written is lost, and the error is that of the source or of the destination.
//
// A copy between a reader and a writer goes through a scratch buffer, the caller's or one of
// 32 KiB on the stack. A copy that has a map on a side goes through the views of parts of
// 1 MiB, which is the scratch: the bytes are not copied one more time there. The source and the
// destination do not overlap.

#include <jio/iocore.hpp>
#include <jio/std/contract.hpp>
#include <jio/std/utility.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <expected>
#include <system_error>
#include <utility>

namespace jio
{
    namespace detail
    {
        inline constexpr std::size_t copy_scratch_size = 32 * 1024;
        inline constexpr size64_t copy_chunk_size = size64_t{1} << 20;

        /// The size of a source as an end offset: errc::invalid_argument if it is not known.
        inline std::expected<offset64_t, error_code> as_end(size64_t total)
        {
            if (total == unknown_size || !std::in_range<offset64_t>(total))
                return std::unexpected(make_error_code(std::errc::invalid_argument));
            return static_cast<offset64_t>(total);
        }

        /// @return the part of the range that starts at `pos`, at most one chunk
        inline offset64_range chunk_at(offset64_t pos, offset64_t end) noexcept
        {
            const auto left = static_cast<size64_t>(end - pos);
            return {pos, pos + static_cast<offset64_t>(std::min(left, copy_chunk_size))};
        }
    } // namespace detail

    /// Reads until buf is full, the data ends or an error occurs: read may return less.
    /// @return the part of buf that was filled, a prefix of buf; shorter than buf only at the
    ///         end of the data or after an error
    mutable_buffer read_full(reader auto &&device, mutable_buffer buf, error_code_ptr ec = nullptr)
    {
        clear_error(ec);
        std::size_t done = 0;
        while (done < buf.size())
        {
            const mutable_buffer part = jio::read(device, buf.subspan(done), ec);
            done += part.size();
            if (has_error(ec) || part.empty())
                break;
        }
        return buf.first(done);
    }

    /// Writes until all of buf is written or an error occurs: write may take less. A device that
    /// takes nothing and reports no error breaks the protocol, and is not waited for.
    /// @return the part of buf that was not written, a suffix of buf: empty unless an error
    ///         occurred
    const_buffer write_all(writer auto &&device, const_buffer buf, error_code_ptr ec = nullptr)
    {
        clear_error(ec);
        while (!buf.empty())
        {
            const const_buffer rest = jio::write(device, buf, ec);
            JIO_Assert(has_error(ec) || rest.size() < buf.size());
            buf = rest;
            if (has_error(ec))
                break;
        }
        return buf;
    }

    // reader to writer

    /// Copies up to `n` bytes of `source` to `destination` through `scratch`, see the head of
    /// this file. `n` is unknown_size for all the data of the source.
    /// @pre !scratch.empty()
    /// @return the number of bytes that were written
    size64_t copy_n(reader auto &&source, writer auto &&destination, size64_t n,
                    mutable_buffer scratch, error_code_ptr ec = nullptr)
    {
        JIO_Expects(!scratch.empty());
        clear_error(ec);
        size64_t copied = 0;
        while (copied < n)
        {
            const auto wanted =
                static_cast<std::size_t>(std::min<size64_t>(scratch.size(), n - copied));
            const mutable_buffer data = jio::read(source, scratch.first(wanted), ec);
            if (has_error(ec) || data.empty())
                break;
            const const_buffer rest = write_all(destination, data, ec);
            copied += data.size() - rest.size();
            if (has_error(ec))
                break;
        }
        return copied;
    }

    /// As above, through a scratch buffer of 32 KiB.
    size64_t copy_n(reader auto &&source, writer auto &&destination, size64_t n,
                    error_code_ptr ec = nullptr)
    {
        std::array<std::byte, detail::copy_scratch_size> scratch;
        return copy_n(source, destination, n, mutable_buffer(scratch), ec);
    }

    /// Copies all the data of `source` to `destination` through `scratch`.
    size64_t copy(reader auto &&source, writer auto &&destination, mutable_buffer scratch,
                  error_code_ptr ec = nullptr)
    {
        return copy_n(source, destination, unknown_size, scratch, ec);
    }

    /// Copies all the data of `source` to `destination` through a scratch buffer of 32 KiB, if
    /// neither of them is a map (for which see below).
    size64_t copy(reader auto &&source, writer auto &&destination, error_code_ptr ec = nullptr)
        requires(!read_map<decltype(source) &> && !write_map<decltype(destination) &>)
    {
        return copy_n(source, destination, unknown_size, ec);
    }

    namespace detail
    {
        /// After a copy into a map that was made longer for a source that ended sooner: the
        /// destination is cut back to what it was or to what was written, the longer of them.
        template <typename Destination>
        void cut_back(Destination &destination, size64_t size_before, size64_t written)
        {
            if constexpr (truncater<Destination &>)
            {
                error_code ignored;
                const size64_t keep = std::max(size_before, written);
                if (jio::size(destination, &ignored) > keep && !ignored)
                    jio::truncate(destination, keep, &ignored);
            }
            else
            {
                might_unused(destination, size_before, written);
            }
        }

        /// Goes over [0, end) in parts of at most one chunk and calls `step(part, e)`, which
        /// gives the number of bytes it moved and sets `e` (which outlives the step, and so the
        /// views in it) on a failure. Stops at a failure, with the error, or at a short part.
        /// @return the number of bytes moved
        size64_t for_parts(offset64_t end, error_code_ptr ec, auto &&step)
        {
            clear_error(ec);
            size64_t moved = 0;
            for (offset64_t pos = 0; pos < end;)
            {
                const offset64_range part = chunk_at(pos, end);
                error_code e;
                const size64_t n = step(part, e);
                moved += n;
                if (e)
                {
                    set_error_or_throw(ec, e);
                    break;
                }
                if (n < range_size(part))
                    break;
                pos = part.end;
            }
            return moved;
        }

        /// Writes a view that has bytes to write, and reports a failure of that.
        template <typename View> void close_view(View &view, error_code_ptr ec)
        {
            if constexpr (closable<View>)
                view.close(ec);
            else
                clear_error(ec);
        }

        /// The end of a source map, the error if it does not know its size.
        template <typename Source> std::expected<offset64_t, error_code> end_of(Source &source)
        {
            return attempt(jio::size, source).and_then(as_end);
        }

        template <typename Source>
        size64_t map_parts(Source &source, error_code_ptr ec, auto &&step)
        {
            const auto end = end_of(source);
            if (!end)
            {
                set_error_or_throw(ec, end.error());
                return 0;
            }
            return for_parts(*end, ec, step);
        }
    } // namespace detail

    /// Copies all the bytes of `source` through its views to `destination`.
    /// @return the number of bytes that were written. Reports errc::invalid_argument, and copies
    ///         nothing, if the source does not know its size.
    size64_t copy(read_map auto &&source, writer auto &&destination, error_code_ptr ec = nullptr)
        requires(!write_map<decltype(destination) &>)
    {
        return detail::map_parts(source, ec,
                                 [&](offset64_range part, error_code &e)
                                 {
                                     return attempter(e)(jio::view_rd, source, part)
                                         .transform(
                                             [&](const auto &view)
                                             {
                                                 const const_buffer data = jio::address(view);
                                                 return data.size() -
                                                        write_all(destination, data, &e).size();
                                             })
                                         .value_or(0);
                                 });
    }

    /// Copies all the bytes of `source` through the views of `destination`, which grows to the
    /// end of the data if it can, and is cut back to it if the last view made it longer than
    /// that and it can be truncated; it does not get shorter than it was.
    /// @return the number of bytes that were copied
    size64_t copy(reader auto &&source, write_map auto &&destination, error_code_ptr ec = nullptr)
        requires(!read_map<decltype(source) &>)
    {
        error_code size_ec;
        const size64_t size_before = jio::size(destination, &size_ec);
        if (size_ec)
        {
            set_error_or_throw(ec, size_ec);
            return 0;
        }
        const size64_t copied =
            detail::for_parts(unknown_offset, ec,
                              [&](offset64_range part, error_code &e)
                              {
                                  if constexpr (is_eofer<decltype(source) &>)
                                  {
                                      // no view, which would make the destination longer, for what
                                      // is not there
                                      if (jio::is_eof(source, &e) || e)
                                          return size64_t{0};
                                  }
                                  error_code read_ec; // closing the view clears e
                                  const size64_t n =
                                      attempter(e)(jio::view_wr, destination, part)
                                          .transform(
                                              [&](auto view)
                                              {
                                                  const mutable_buffer room = jio::address(view);
                                                  const size64_t got =
                                                      read_full(source, room, &read_ec).size();
                                                  detail::close_view(view, &e);
                                                  return got;
                                              })
                                          .value_or(0);
                                  if (!e && read_ec)
                                      e = read_ec;
                                  return n;
                              });
        detail::cut_back(destination, size_before, copied);
        return copied;
    }

    /// Copies all the bytes of `source` through its views to the views of `destination`, which
    /// grows to the end of the data if it can.
    /// @return the number of bytes that were copied. Reports errc::invalid_argument, and copies
    ///         nothing, if the source does not know its size.
    size64_t copy(read_map auto &&source, write_map auto &&destination, error_code_ptr ec = nullptr)
    {
        return detail::map_parts(
            source, ec,
            [&](offset64_range part, error_code &e)
            {
                const attempter attempt_in(e);
                return attempt_in(jio::view_rd, source, part)
                    .and_then(
                        [&](const auto &read_view)
                        {
                            return attempt_in(jio::view_wr, destination, part)
                                .transform(
                                    [&](auto write_view)
                                    {
                                        const const_buffer data = jio::address(read_view);
                                        const mutable_buffer room = jio::address(write_view);
                                        JIO_Assert(data.size() == room.size());
                                        std::ranges::copy(data, room.begin());
                                        detail::close_view(write_view, &e);
                                        return static_cast<size64_t>(data.size());
                                    });
                        })
                    .value_or(0);
            });
    }
} // namespace jio
