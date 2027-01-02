#pragma once

// Devices over files, as streams: every read and write is a system call on the handle, and the
// offset of the device is the position of the file (read, write and lseek; ReadFile, WriteFile
// and SetFilePointerEx), so `offset` and `seek` are system calls. A handle has one operator, the
// device: it is not shared, and there is no cached size.
//   file_reader   [ sequence, random_access, forward_access ] [ reader, is_eofer, sizer ]
//   file_writer   [ sequence, random_access, forward_access ] [ writer, syncer, truncater, sizer ]
//   file_device   both of them
//
// Opening is not part of the io protocol: it is the constructor. Each class is a handle on an
// implementation that is private to the library (pimpl), so the headers of the platform are not
// needed to use it; with JIO_HEADER_ONLY, which the target jetio::jetio_header_only defines,
// the implementation is included instead of compiled.
//
// A device is always open: the constructor throws io_error if the file cannot be opened, and
// `make` gives the error instead, as a std::expected (the two ways to make a device of this
// library that can fail). Only a device that was moved from holds nothing.
//
// `native_handle()` gives the handle of the system (a file descriptor on POSIX, a HANDLE on
// Windows) for what the library does not do. It is the device's: it is valid while the device is,
// and is closed by it. The caller does not read, write or seek through it meanwhile.
//
// A device can also take a handle that the caller opened: `file_reader(adopt, handle)` and
// `make(adopt, handle)`. The device owns it then, and closes it (to keep one, the caller gives a
// duplicate, which shares the position). The handle has to be of a file that has a position,
// which is not a pipe, a socket or a terminal (see sequence_stream.hpp for those): it is refused
// (errc::invalid_seek), and stays the caller's; so it does if the construction fails. The device
// starts at the position that the handle has. What the caller has to see to, and is not checked:
// the handle is open for what the class does (a reader is not given a handle that is write
// only); on Windows it is not overlapped (FILE_FLAG_OVERLAPPED); on POSIX it is not O_APPEND,
// for which a write goes to the end, not to the offset.
//
// The destructor closes the file as well as it can and drops a failure; `close` reports it. On
// POSIX, interrupted system calls are retried, except the close.

#include <jio/error.hpp>
#include <jio/io/native_handle.hpp>
#include <jio/iocore.hpp>
#include <jio/offset.hpp>
#include <jio/path/path.hpp>

#include <expected>
#include <memory>

namespace jio
{
    /// What opening a file does when it exists and when it does not.
    enum class open_mode
    {
        existing,   ///< the file must exist
        create,     ///< an existing file is kept, a missing one is created
        create_new, ///< the file must not exist
        empty,      ///< an existing file is emptied, a missing one is created
    };

    /// What else opening a file does, to be combined with `|`.
    enum class open_flags : unsigned
    {
        none = 0,
        create_parent_dir = 1, ///< the directories above the file are made if they are missing
        remove_on_close = 2,   ///< the file is removed when the device is closed or destroyed
    };
    constexpr open_flags operator|(open_flags a, open_flags b) noexcept
    {
        return static_cast<open_flags>(static_cast<unsigned>(a) | static_cast<unsigned>(b));
    }
    constexpr bool has_flag(open_flags flags, open_flags flag) noexcept
    {
        return (static_cast<unsigned>(flags) & static_cast<unsigned>(flag)) != 0;
    }

    namespace detail
    {
        template <file_access> class file_stream;
    } // namespace detail

    /// Reads a file. Operations need a device that was not moved from (checked, critical).
    class file_reader
    {
    public:
        /// Opens the file, which must exist, with open_mode::existing.
        /// @pre file.is_normalized() (critical)
        /// @throws if it cannot be opened
        explicit file_reader(const path &file);
        /// The same, giving the error instead of throwing it.
        [[nodiscard]] static std::expected<file_reader, error_code> make(const path &file);
        /// Takes the open file `handle`, see the head of this file.
        /// @pre handle is valid (critical)
        /// @throws if the handle is not of a file that has a position
        explicit file_reader(adopt_t, native_handle_type handle);
        /// The same, giving the error instead of throwing it.
        [[nodiscard]] static std::expected<file_reader, error_code> make(adopt_t,
                                                                         native_handle_type handle);
        file_reader(file_reader &&other) noexcept;
        file_reader &operator=(file_reader &&other) noexcept;
        ~file_reader();

        /// Closes the handle, as the destructor does, and reports a failure. The device is
        /// moved from after it, also when the close fails.
        /// @pre the device was not moved from or closed (critical)
        void close(error_code_ptr ec = nullptr);

        mutable_buffer read(mutable_buffer buf, error_code_ptr ec = nullptr);
        offset64_t offset(error_code_ptr ec = nullptr) const;
        offset64_t seek(offset64_t off, error_code_ptr ec = nullptr);
        size64_t size(error_code_ptr ec = nullptr) const;
        bool is_eof(error_code_ptr ec = nullptr) const;
        /// The handle of the system, which the device owns: see the head of this file.
        [[nodiscard]] native_handle_type native_handle() const noexcept;

    private:
        using impl_type = detail::file_stream<detail::file_access::read>;
        explicit file_reader(std::unique_ptr<impl_type> impl) noexcept;
        impl_type &impl_() const noexcept;
        std::unique_ptr<impl_type> m_impl;
    };

    /// Writes a file. Operations need a device that was not moved from (checked, critical).
    class file_writer
    {
    public:
        /// @pre file.is_normalized() (critical)
        /// @throws if the file cannot be opened
        explicit file_writer(const path &file, open_mode mode, open_flags flags = open_flags::none);
        /// The same, giving the error instead of throwing it.
        [[nodiscard]] static std::expected<file_writer, error_code> make(
            const path &file, open_mode mode, open_flags flags = open_flags::none);
        /// Takes the open file `handle`, see the head of this file.
        /// @pre handle is valid (critical)
        /// @throws if the handle is not of a file that has a position
        explicit file_writer(adopt_t, native_handle_type handle);
        /// The same, giving the error instead of throwing it.
        [[nodiscard]] static std::expected<file_writer, error_code> make(adopt_t,
                                                                         native_handle_type handle);
        file_writer(file_writer &&other) noexcept;
        file_writer &operator=(file_writer &&other) noexcept;
        ~file_writer();

        /// Closes the handle, as the destructor does, and reports a failure. The device is
        /// moved from after it, also when the close fails.
        /// @pre the device was not moved from or closed (critical)
        void close(error_code_ptr ec = nullptr);

        const_buffer write(const_buffer buf, error_code_ptr ec = nullptr);
        offset64_t offset(error_code_ptr ec = nullptr) const;
        offset64_t seek(offset64_t off, error_code_ptr ec = nullptr);
        size64_t size(error_code_ptr ec = nullptr) const;
        void sync(error_code_ptr ec = nullptr);
        /// @return the size afterwards; on an error the unchanged size
        size64_t truncate(size64_t new_size, error_code_ptr ec = nullptr);
        /// The handle of the system, which the device owns: see the head of this file.
        [[nodiscard]] native_handle_type native_handle() const noexcept;

    private:
        using impl_type = detail::file_stream<detail::file_access::write>;
        explicit file_writer(std::unique_ptr<impl_type> impl) noexcept;
        impl_type &impl_() const noexcept;
        std::unique_ptr<impl_type> m_impl;
    };

    /// Reads and writes a file. Operations need a device that was not moved from (checked,
    /// critical).
    class file_device
    {
    public:
        /// @pre file.is_normalized() (critical)
        /// @throws if the file cannot be opened
        explicit file_device(const path &file, open_mode mode, open_flags flags = open_flags::none);
        /// The same, giving the error instead of throwing it.
        [[nodiscard]] static std::expected<file_device, error_code> make(
            const path &file, open_mode mode, open_flags flags = open_flags::none);
        /// Takes the open file `handle`, see the head of this file.
        /// @pre handle is valid (critical)
        /// @throws if the handle is not of a file that has a position
        explicit file_device(adopt_t, native_handle_type handle);
        /// The same, giving the error instead of throwing it.
        [[nodiscard]] static std::expected<file_device, error_code> make(adopt_t,
                                                                         native_handle_type handle);
        file_device(file_device &&other) noexcept;
        file_device &operator=(file_device &&other) noexcept;
        ~file_device();

        /// Closes the handle, as the destructor does, and reports a failure. The device is
        /// moved from after it, also when the close fails.
        /// @pre the device was not moved from or closed (critical)
        void close(error_code_ptr ec = nullptr);

        mutable_buffer read(mutable_buffer buf, error_code_ptr ec = nullptr);
        const_buffer write(const_buffer buf, error_code_ptr ec = nullptr);
        offset64_t offset(error_code_ptr ec = nullptr) const;
        offset64_t seek(offset64_t off, error_code_ptr ec = nullptr);
        size64_t size(error_code_ptr ec = nullptr) const;
        bool is_eof(error_code_ptr ec = nullptr) const;
        void sync(error_code_ptr ec = nullptr);
        /// @return the size afterwards; on an error the unchanged size
        size64_t truncate(size64_t new_size, error_code_ptr ec = nullptr);
        /// The handle of the system, which the device owns: see the head of this file.
        [[nodiscard]] native_handle_type native_handle() const noexcept;

    private:
        using impl_type = detail::file_stream<detail::file_access::read_write>;
        explicit file_device(std::unique_ptr<impl_type> impl) noexcept;
        impl_type &impl_() const noexcept;
        std::unique_ptr<impl_type> m_impl;
    };
} // namespace jio

#ifdef JIO_HEADER_ONLY
#include <jio/io/detail/file_stream.ipp>
#endif
