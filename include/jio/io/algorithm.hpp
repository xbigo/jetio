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
#include <optional>
#include <ranges>
#include <system_error>
#include <utility>

namespace jio
{
    namespace detail
    {
        inline constexpr std::size_t copy_scratch_size = 32 * 1024;
        inline constexpr size64_t copy_chunk_size = size64_t{1} << 20;

        /// The parts of [0, end), of at most one chunk each, as a range
        inline auto chunks(offset64_t end) noexcept
        {
            const auto total = static_cast<size64_t>(end);
            const size64_t count = total / copy_chunk_size + (total % copy_chunk_size != 0);
            return std::views::iota(size64_t{0}, count) |
                   std::views::transform(
                       [total](size64_t i)
                       {
                           const size64_t begin = i * copy_chunk_size;
                           return offset64_range{
                               static_cast<offset64_t>(begin),
                               static_cast<offset64_t>(std::min(begin + copy_chunk_size, total))};
                       });
        }

        /// Runs the operations of a range of results, which are made one after the other as the
        /// range is walked, until one of them gives an error.
        /// @return std::expected<void, error_code>, with the first error
        inline constexpr auto first_error = []<std::ranges::input_range Results>(Results &&results)
            -> std::expected<void, error_code>
        {
            for (auto &&result : results)
                if (!result)
                    return result;
            return {};
        };

        /// The parts of a source of which `total` bytes are known: errc::invalid_argument if it is
        /// not known.
        inline std::expected<decltype(chunks(0)), error_code> as_parts(size64_t total)
        {
            if (total == unknown_size || !std::in_range<offset64_t>(total))
                return std::unexpected(make_error_code(std::errc::invalid_argument));
            return chunks(static_cast<offset64_t>(total));
        }

        /// The parts of the bytes of a source map, the error if it does not know its size.
        template <typename Source>
        std::expected<decltype(chunks(0)), error_code> parts_of(Source &source)
        {
            return attempt(jio::size, source).and_then(as_parts);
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

        /// Writes a view that has bytes to write, and reports a failure of that.
        template <typename View> void close_view(View &view, error_code_ptr ec)
        {
            if constexpr (closable<View>)
                view.close(ec);
            else
                clear_error(ec);
        }
    } // namespace detail

    namespace detail
    {
        /// The last stage of a copy: the bytes of `view` are written to `destination`.
        inline constexpr auto write_out = [](const read_view auto &view, writer auto &&destination,
                                             size64_t &copied, error_code_ptr ec)
        {
            const const_buffer data = jio::address(view);
            const const_buffer rest = write_all(destination, data, ec);
            copied += data.size() - rest.size();
        };

        /// The last stage of a copy: `view` is filled from `source` and written to its device
        /// by close. `ended` says that the data of `source` has ended, or that it failed.
        inline constexpr auto fill_in = [](write_view auto &view, reader auto &&source,
                                           size64_t &copied, bool &ended, error_code_ptr ec)
        {
            const mutable_buffer room = jio::address(view);
            const mutable_buffer data = read_full(source, room, ec);
            copied += data.size();
            ended = data.size() < room.size();
            if (!has_error(ec))
                close_view(view, ec);
        };

        /// The last stage of a copy: the bytes of `from` are copied to `to`, which is closed.
        inline constexpr auto copy_between =
            [](const read_view auto &from, write_view auto &to, size64_t &copied, error_code_ptr ec)
        {
            const const_buffer data = jio::address(from);
            const mutable_buffer room = jio::address(to);
            JIO_Assert(data.size() == room.size());
            std::ranges::copy(data, room.begin());
            copied += data.size();
            close_view(to, ec);
        };
    } // namespace detail

    // map to writer

    /// Copies all the bytes of `source` through its views to `destination`.
    /// @return the number of bytes that were written. Reports errc::invalid_argument, and copies
    ///         nothing, if the source does not know its size.
    size64_t copy(read_map auto &&source, writer auto &&destination, error_code_ptr ec = nullptr)
        requires(!write_map<decltype(destination) &>)
    {
        size64_t copied = 0;
        const auto make_view = [&](offset64_range part)
        { return attempt(jio::view_rd, source, part); };
        const auto write_view = [&](const auto &view)
        { return attempt(detail::write_out, view, destination, copied); };
        const auto stages = [&](auto parts)
        {
            return parts | std::views::transform(make_view) |
                   std::views::transform(jio::then(write_view));
        };
        const auto result = detail::parts_of(source).transform(stages).and_then(jio::first_error);
        jio::report(result, ec);
        return copied;
    }

    // reader to map

    /// Copies all the bytes of `source` through the views of `destination`, which grows to the
    /// end of the data if it can, and is cut back to it if the last view made it longer than
    /// that and it can be truncated; it does not get shorter than it was. The copy ends when a
    /// read gives less than the view has room for: the data is at its end, or there is an error.
    /// @return the number of bytes that were copied
    size64_t copy(reader auto &&source, write_map auto &&destination, error_code_ptr ec = nullptr)
        requires(!read_map<decltype(source) &>)
    {
        size64_t copied = 0;
        bool ended = false;
        std::optional<size64_t> size_before;
        const auto make_view = [&](offset64_range part)
        { return attempt(jio::view_wr, destination, part); };
        const auto fill_view = [&](auto view)
        { return attempt(detail::fill_in, view, source, copied, ended); };
        const auto stages = [&]
        {
            return detail::chunks(unknown_offset) |
                   std::views::take_while([&](const auto &) { return !ended; }) |
                   std::views::transform(make_view) | std::views::transform(jio::then(fill_view));
        };
        const auto result = attempt(jio::size, destination)
                                .transform([&](size64_t current) { size_before = current; })
                                .transform(stages)
                                .and_then(jio::first_error);
        if (size_before)
            detail::cut_back(destination, *size_before, copied);
        jio::report(result, ec);
        return copied;
    }

    // map to map

    /// Copies all the bytes of `source` through its views to the views of `destination`, which
    /// grows to the end of the data if it can.
    /// @return the number of bytes that were copied. Reports errc::invalid_argument, and copies
    ///         nothing, if the source does not know its size.
    size64_t copy(read_map auto &&source, write_map auto &&destination, error_code_ptr ec = nullptr)
    {
        size64_t copied = 0;
        // each stage gives the next what it needs: the part, then both views
        const auto read_part = [&](offset64_range part)
        {
            return attempt(jio::view_rd, source, part)
                .transform([&](auto view) { return std::pair{part, std::move(view)}; });
        };
        const auto open_write = [&](auto &&opened)
        {
            return attempt(jio::view_wr, destination, opened.first)
                .transform([&](auto view)
                           { return std::pair{std::move(opened.second), std::move(view)}; });
        };
        const auto copy_views = [&](auto &&views)
        { return attempt(detail::copy_between, views.first, views.second, copied); };
        const auto stages = [&](auto parts)
        {
            return parts | std::views::transform(read_part) |
                   std::views::transform(jio::then(open_write)) |
                   std::views::transform(jio::then(copy_views));
        };
        const auto result = detail::parts_of(source).transform(stages).and_then(jio::first_error);
        jio::report(result, ec);
        return copied;
    }
} // namespace jio
