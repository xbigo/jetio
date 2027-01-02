#pragma once

// Adaptors that keep a buffer, so that a device that is slow to call (a file, a socket: a system
// call each) is called for large parts, and the callers can read and write small ones. The
// devices of the library have no buffer (see the io protocol); this is where it is.
//
//   buffered_reader  reads the device in parts of the size of the buffer
//   buffered_writer  collects what is written, and writes it to the device in parts
//
// They refer to the device and do not own it, as every adaptor does, and own the buffer (64 KiB
// if not said). They are not movable or copyable, since the buffer is the state of the
// device: the offset of the device is not the offset the user sees while bytes are in it.
// The wrapped device is not used by others meanwhile.

#include <jio/io/algorithm.hpp>
#include <jio/iocore.hpp>
#include <jio/std/checked.hpp>

#include <algorithm>
#include <cstddef>
#include <memory>
#include <system_error>

namespace jio
{
    inline constexpr std::size_t default_buffer_capacity = 64 * 1024;

    /// Reads a device through a buffer: a read that the buffer can serve does not call the
    /// device, and a read of as much as the buffer holds, with nothing buffered, goes to the
    /// device directly. `peek` and `consume` give the parsers of text and of frames the bytes
    /// before they are taken.
    /// Provides [ reader, is_eofer ] and, as the wrapped device provides it, [ sequence,
    /// forward_access, random_access, sizer ].
    template <typename Device>
        requires reader<Device &>
    class buffered_reader
    {
    public:
        /// Nothing to do on destruction: does nothing, and the object stays usable.
        void close(error_code_ptr ec = nullptr) noexcept { clear_error(ec); }
        /// @pre capacity > 0
        explicit buffered_reader(Device &device, std::size_t capacity = default_buffer_capacity)
            : m_device(device), m_buffer(std::make_unique_for_overwrite<std::byte[]>(capacity)),
              m_capacity(capacity)
        {
            JIO_Expects(capacity > 0);
        }
        buffered_reader(const buffered_reader &) = delete;
        buffered_reader &operator=(const buffered_reader &) = delete;

        Device &underlying() noexcept { return m_device; }
        const Device &underlying() const noexcept { return m_device; }
        /// @return how many bytes are in the buffer, read from the device and not taken
        std::size_t buffered() const noexcept { return m_end - m_begin; }

        /// @return the bytes in the buffer: as many as the device gave at once if it was empty,
        ///         and none only at the end of the data or after an error. They are not taken:
        ///         see `consume`. Valid until the next operation.
        const_buffer peek(error_code_ptr ec = nullptr)
        {
            if (m_begin == m_end)
            {
                if (!fill_(ec))
                    return {};
            }
            else
            {
                clear_error(ec);
            }
            return {m_buffer.get() + m_begin, m_end - m_begin};
        }

        /// Takes `n` bytes of the buffer: the next read starts after them.
        /// @pre n <= buffered()
        void consume(std::size_t n) noexcept
        {
            JIO_Expects(n <= buffered());
            m_begin += n;
        }

        mutable_buffer read(mutable_buffer buf, error_code_ptr ec = nullptr)
        {
            if (m_begin == m_end && buf.size() >= m_capacity)
                return jio::read(m_device, buf, ec); // nothing to gain from a copy
            if (buf.empty())
            {
                clear_error(ec);
                return buf;
            }
            const const_buffer available = peek(ec);
            if (available.empty())
                return buf.first(0); // the end of the data, or the error that peek reported
            const std::size_t count = std::min(buf.size(), available.size());
            std::copy_n(available.begin(), count, buf.begin());
            consume(count);
            return buf.first(count);
        }

        bool is_eof(error_code_ptr ec = nullptr)
        {
            return peek(ec).empty(); // after an error too: nothing can be read
        }

        /// The offset of what is taken, which is less than the one of the device.
        offset64_t offset(error_code_ptr ec = nullptr) const
            requires sequence<Device &>
        {
            const offset64_t device_offset = jio::offset(m_device, ec);
            return device_offset - static_cast<offset64_t>(buffered());
        }

        /// Moves in the buffer if the offset is in the part that is not taken, and otherwise
        /// moves the device and drops the buffer.
        offset64_t seek(offset64_t off, error_code_ptr ec = nullptr)
            requires random_access<Device &> && sequence<Device &>
        {
            return move_(off, ec, [&] { return jio::seek(m_device, off, ec); });
        }

        offset64_t seek_forward(offset64_t off, error_code_ptr ec = nullptr)
            requires forward_access<Device &>
        {
            return move_(off, ec, [&] { return jio::seek_forward(m_device, off, ec); });
        }

        size64_t size(error_code_ptr ec = nullptr) const
            requires sizer<Device &>
        {
            return jio::size(m_device, ec);
        }

    private:
        bool fill_(error_code_ptr ec)
        {
            m_begin = m_end = 0;
            const mutable_buffer got = jio::read(m_device, {m_buffer.get(), m_capacity}, ec);
            if (has_error(ec) || got.empty())
                return false;
            m_end = got.size();
            return true;
        }

        template <typename MoveDevice>
        offset64_t move_(offset64_t off, error_code_ptr ec, MoveDevice move_device)
        {
            const offset64_t taken = offset(ec);
            if (has_error(ec))
                return taken;
            const auto ahead = checked_sub(off, taken);
            if (ahead && *ahead >= 0 && std::cmp_less_equal(*ahead, buffered()))
            {
                m_begin += static_cast<std::size_t>(*ahead);
                clear_error(ec);
                return off;
            }
            const offset64_t result = move_device();
            if (!has_error(ec))
                m_begin = m_end = 0;
            return has_error(ec) ? taken : result;
        }

        Device &m_device;
        std::unique_ptr<std::byte[]> m_buffer;
        std::size_t m_capacity;
        std::size_t m_begin = 0;
        std::size_t m_end = 0;
    };

    /// Writes to a device through a buffer: what is written is collected, and goes to the device
    /// when the buffer is full, on `flush`, on `sync`, before the device is moved, and when the
    /// adaptor is destroyed, which drops a failure and throws nothing: to see it, call `close`. A
    /// write of as much as the buffer holds goes to the device directly.
    /// A write that is accepted into the buffer has not failed yet: a failure of the device
    /// comes with the operation that flushes, which is the one that reports it (the bytes that
    /// were not written stay in the buffer, and `flush` can be called again).
    /// Provides [ writer, syncer ] and, as the wrapped device provides it, [ sequence,
    /// forward_access, random_access ].
    template <typename Device>
        requires writer<Device &>
    class buffered_writer
    {
    public:
        /// @pre capacity > 0
        explicit buffered_writer(Device &device, std::size_t capacity = default_buffer_capacity)
            : m_device(device), m_buffer(std::make_unique_for_overwrite<std::byte[]>(capacity)),
              m_capacity(capacity)
        {
            JIO_Expects(capacity > 0);
        }
        buffered_writer(const buffered_writer &) = delete;
        buffered_writer &operator=(const buffered_writer &) = delete;

        ~buffered_writer()
        {
            if (m_closed)
                return;
            try
            {
                error_code dropped;
                close(&dropped);
            }
            catch (...) // NOLINT(bugprone-empty-catch) a destructor must not throw
            {
            }
        }

        /// Writes what is collected and reports a failure. What could not be written is dropped
        /// then, and the adaptor is moved from. If it throws (no `ec`, or the device throws)
        /// what is not written is still in the buffer, and the destructor tries again.
        /// @pre the adaptor was not closed
        void close(error_code_ptr ec = nullptr)
        {
            JIO_Expects(!m_closed);
            flush(ec);
            m_size = 0;
            m_closed = true;
        }

        Device &underlying() noexcept { return m_device; }
        const Device &underlying() const noexcept { return m_device; }
        /// @return how many bytes are in the buffer, written to the adaptor and not to the device
        std::size_t buffered() const noexcept { return m_size; }

        const_buffer write(const_buffer buf, error_code_ptr ec = nullptr)
        {
            if (buf.empty())
            {
                clear_error(ec);
                return buf;
            }
            if (buf.size() > m_capacity - m_size)
            {
                flush(ec);
                if (has_error(ec))
                    return buf;
            }
            if (buf.size() >= m_capacity)
                return jio::write(m_device, buf, ec); // nothing to gain from a copy
            std::copy(buf.begin(), buf.end(), m_buffer.get() + m_size);
            m_size += buf.size();
            clear_error(ec);
            return buf.last(0);
        }

        /// Writes the buffer to the device. On an error, also when it is thrown, what was not
        /// written stays in it, and what was written is not there any more.
        void flush(error_code_ptr ec = nullptr)
        {
            error_code written_ec;
            const const_buffer rest = write_all(m_device, {m_buffer.get(), m_size}, &written_ec);
            std::copy(rest.begin(), rest.end(), m_buffer.get()); // the rest is at the end
            m_size = rest.size();
            if (written_ec)
                set_error_or_throw(ec, written_ec);
            else
                clear_error(ec);
        }

        /// Flushes, then syncs the device.
        void sync(error_code_ptr ec = nullptr)
            requires syncer<Device &>
        {
            flush(ec);
            if (!has_error(ec))
                jio::sync(m_device, ec);
        }

        /// The offset that the next write is at: the one of the device and what is buffered.
        offset64_t offset(error_code_ptr ec = nullptr) const
            requires sequence<Device &>
        {
            const offset64_t device_offset = jio::offset(m_device, ec);
            const auto total = checked_add(device_offset, static_cast<offset64_t>(m_size));
            JIO_Assert(total.has_value());
            return *total;
        }

        /// Flushes, then moves the device.
        /// @return the offset afterwards, see seek of the device; on a failed flush the offset
        ///         unchanged
        offset64_t seek(offset64_t off, error_code_ptr ec = nullptr)
            requires random_access<Device &> && sequence<Device &>
        {
            flush(ec);
            if (has_error(ec))
                return unchanged_offset_();
            return jio::seek(m_device, off, ec);
        }

        offset64_t seek_forward(offset64_t off, error_code_ptr ec = nullptr)
            requires forward_access<Device &>
        {
            flush(ec);
            if (has_error(ec))
                return unchanged_offset_();
            return jio::seek_forward(m_device, off, ec);
        }

    private:
        offset64_t unchanged_offset_() const
            requires sequence<Device &>
        {
            error_code ignored;
            return offset(&ignored);
        }

        Device &m_device;
        std::unique_ptr<std::byte[]> m_buffer;
        std::size_t m_capacity;
        std::size_t m_size = 0;
        bool m_closed = false;
    };
} // namespace jio
