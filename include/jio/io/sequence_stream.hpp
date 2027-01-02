#pragma once

// Devices over a handle that has no position: a pipe, a socket, a terminal, the standard
// streams. They only go forward, so they have the operations of the protocol that do:
//   sequence_reader   [ reader ]
//   sequence_writer   [ writer ]
//   sequence_device   [ reader, writer ]
// There is no offset, seek, size, is_eof, truncate or sync: a file that has a position is a
// file device (file_stream.hpp). The end of the data is a read that gives nothing.
//
// The device is made of a handle that the caller opened: `sequence_reader(adopt, handle)`. The
// device owns it and closes it (to keep one, the caller gives a duplicate), and the caller does
// not read, write or close it meanwhile. Nothing is refused: the only failure of the constructor
// is the allocation, and then the handle is still the caller's. What the caller has to see to,
// and is not checked: the handle is open for what the class does, it is blocking (an EAGAIN is
// an error of the call, not retried), and on Windows it is not overlapped. The errors are the
// codes of the system, not renamed (errc::broken_pipe, errc::connection_reset). A program that
// writes to a pipe or a socket ignores SIGPIPE itself: the library does not change signals.
//
// Like the file devices, each class is a handle on an implementation that is private to the
// library, and a device that was moved from holds nothing: only destruction and assignment are
// valid there (checked, critical). `native_handle()` gives the handle, which the device owns.
// The destructor closes the handle as well as it can and drops a failure; `close` reports it.

#include <jio/error.hpp>
#include <jio/io/native_handle.hpp>
#include <jio/iocore.hpp>
#include <jio/offset.hpp>

#include <memory>

namespace jio
{
    namespace detail
    {
        template <file_access> class sequence_stream;
    } // namespace detail

    /// Reads a handle that has no position.
    class sequence_reader
    {
    public:
        /// @pre handle is valid (critical)
        explicit sequence_reader(adopt_t, native_handle_type handle);
        sequence_reader(sequence_reader &&other) noexcept;
        sequence_reader &operator=(sequence_reader &&other) noexcept;
        ~sequence_reader();

        /// Closes the handle, as the destructor does, and reports a failure. The device is
        /// moved from after it, also when the close fails.
        /// @pre the device was not moved from or closed (critical)
        void close(error_code_ptr ec = nullptr);

        /// Gives nothing at the end of the data.
        mutable_buffer read(mutable_buffer buf, error_code_ptr ec = nullptr);
        [[nodiscard]] native_handle_type native_handle() const noexcept;

    private:
        using impl_type = detail::sequence_stream<detail::file_access::read>;
        impl_type &impl_() const noexcept;
        std::unique_ptr<impl_type> m_impl;
    };

    /// Writes a handle that has no position.
    class sequence_writer
    {
    public:
        /// @pre handle is valid (critical)
        explicit sequence_writer(adopt_t, native_handle_type handle);
        sequence_writer(sequence_writer &&other) noexcept;
        sequence_writer &operator=(sequence_writer &&other) noexcept;
        ~sequence_writer();

        /// Closes the handle, as the destructor does, and reports a failure. The device is
        /// moved from after it, also when the close fails.
        /// @pre the device was not moved from or closed (critical)
        void close(error_code_ptr ec = nullptr);

        const_buffer write(const_buffer buf, error_code_ptr ec = nullptr);
        [[nodiscard]] native_handle_type native_handle() const noexcept;

    private:
        using impl_type = detail::sequence_stream<detail::file_access::write>;
        impl_type &impl_() const noexcept;
        std::unique_ptr<impl_type> m_impl;
    };

    /// Reads and writes a handle that has no position (a socket).
    class sequence_device
    {
    public:
        /// @pre handle is valid (critical)
        explicit sequence_device(adopt_t, native_handle_type handle);
        sequence_device(sequence_device &&other) noexcept;
        sequence_device &operator=(sequence_device &&other) noexcept;
        ~sequence_device();

        /// Closes the handle, as the destructor does, and reports a failure. The device is
        /// moved from after it, also when the close fails.
        /// @pre the device was not moved from or closed (critical)
        void close(error_code_ptr ec = nullptr);

        mutable_buffer read(mutable_buffer buf, error_code_ptr ec = nullptr);
        const_buffer write(const_buffer buf, error_code_ptr ec = nullptr);
        [[nodiscard]] native_handle_type native_handle() const noexcept;

    private:
        using impl_type = detail::sequence_stream<detail::file_access::read_write>;
        impl_type &impl_() const noexcept;
        std::unique_ptr<impl_type> m_impl;
    };
} // namespace jio

#ifdef JIO_HEADER_ONLY
#include <jio/io/detail/sequence_stream.ipp>
#endif
