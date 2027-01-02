#pragma once

// The implementation of file_stream.hpp: included by the header with JIO_HEADER_ONLY, otherwise
// by src/file_stream.cpp only.

#include <jio/io/file_stream.hpp>

#if defined(_WIN32)
#include <jio/io/detail/file_stream_windows.ipp>
#else
#include <jio/io/detail/file_stream_posix.ipp>
#endif

#ifdef JIO_HEADER_ONLY
#define JIO_INLINE inline
#else
#define JIO_INLINE
#endif

namespace jio
{
    // file_reader

    JIO_INLINE file_reader::file_reader(const path &file, error_code_ptr close_ec)
        : file_reader(detail::open_stream<detail::file_access::read>(file, open_mode::existing,
                                                                     close_ec, nullptr))
    {
    }
    JIO_INLINE file_reader::file_reader(adopt_t, native_handle_type handle, error_code_ptr close_ec)
        : file_reader(detail::adopt_stream<detail::file_access::read>(handle, close_ec, nullptr))
    {
    }
    JIO_INLINE std::expected<file_reader, error_code> file_reader::make(adopt_t,
                                                                        native_handle_type handle,
                                                                        error_code_ptr close_ec)
    {
        error_code ec;
        auto impl = detail::adopt_stream<detail::file_access::read>(handle, close_ec, &ec);
        if (!impl)
            return std::unexpected(ec);
        return file_reader(std::move(impl));
    }
    JIO_INLINE file_reader::file_reader(std::unique_ptr<impl_type> impl) noexcept
        : m_impl(std::move(impl))
    {
        JIO_Expects_critical(m_impl != nullptr);
    }
    JIO_INLINE std::expected<file_reader, error_code> file_reader::make(const path &file,
                                                                        error_code_ptr close_ec)
    {
        error_code ec;
        auto impl = detail::open_stream<detail::file_access::read>(file, open_mode::existing,
                                                                   close_ec, &ec);
        if (!impl)
            return std::unexpected(ec);
        return file_reader(std::move(impl));
    }
    JIO_INLINE file_reader::file_reader(file_reader &&) noexcept = default;
    JIO_INLINE file_reader &file_reader::operator=(file_reader &&) noexcept = default;
    JIO_INLINE file_reader::~file_reader() = default;

    JIO_INLINE native_handle_type file_reader::native_handle() const noexcept
    {
        return impl_().native_handle();
    }
    JIO_INLINE file_reader::impl_type &file_reader::impl_() const noexcept
    {
        JIO_Expects_critical(m_impl);
        return *m_impl;
    }
    JIO_INLINE mutable_buffer file_reader::read(mutable_buffer buf, error_code_ptr ec)
    {
        return impl_().read(buf, ec);
    }
    JIO_INLINE offset64_t file_reader::offset(error_code_ptr ec) const
    {
        return impl_().offset(ec);
    }
    JIO_INLINE offset64_t file_reader::seek(offset64_t off, error_code_ptr ec)
    {
        return impl_().seek(off, ec);
    }
    JIO_INLINE size64_t file_reader::size(error_code_ptr ec) const
    {
        return impl_().size(ec);
    }
    JIO_INLINE bool file_reader::is_eof(error_code_ptr ec) const
    {
        return impl_().is_eof(ec);
    }

    // file_writer

    JIO_INLINE file_writer::file_writer(const path &file, open_mode mode, error_code_ptr close_ec)
        : file_writer(
              detail::open_stream<detail::file_access::write>(file, mode, close_ec, nullptr))
    {
    }
    JIO_INLINE file_writer::file_writer(adopt_t, native_handle_type handle, error_code_ptr close_ec)
        : file_writer(detail::adopt_stream<detail::file_access::write>(handle, close_ec, nullptr))
    {
    }
    JIO_INLINE std::expected<file_writer, error_code> file_writer::make(adopt_t,
                                                                        native_handle_type handle,
                                                                        error_code_ptr close_ec)
    {
        error_code ec;
        auto impl = detail::adopt_stream<detail::file_access::write>(handle, close_ec, &ec);
        if (!impl)
            return std::unexpected(ec);
        return file_writer(std::move(impl));
    }
    JIO_INLINE file_writer::file_writer(std::unique_ptr<impl_type> impl) noexcept
        : m_impl(std::move(impl))
    {
        JIO_Expects_critical(m_impl != nullptr);
    }
    JIO_INLINE std::expected<file_writer, error_code> file_writer::make(const path &file,
                                                                        open_mode mode,
                                                                        error_code_ptr close_ec)
    {
        error_code ec;
        auto impl = detail::open_stream<detail::file_access::write>(file, mode, close_ec, &ec);
        if (!impl)
            return std::unexpected(ec);
        return file_writer(std::move(impl));
    }
    JIO_INLINE file_writer::file_writer(file_writer &&) noexcept = default;
    JIO_INLINE file_writer &file_writer::operator=(file_writer &&) noexcept = default;
    JIO_INLINE file_writer::~file_writer() = default;

    JIO_INLINE native_handle_type file_writer::native_handle() const noexcept
    {
        return impl_().native_handle();
    }
    JIO_INLINE file_writer::impl_type &file_writer::impl_() const noexcept
    {
        JIO_Expects_critical(m_impl);
        return *m_impl;
    }
    JIO_INLINE const_buffer file_writer::write(const_buffer buf, error_code_ptr ec)
    {
        return impl_().write(buf, ec);
    }
    JIO_INLINE offset64_t file_writer::offset(error_code_ptr ec) const
    {
        return impl_().offset(ec);
    }
    JIO_INLINE offset64_t file_writer::seek(offset64_t off, error_code_ptr ec)
    {
        return impl_().seek(off, ec);
    }
    JIO_INLINE size64_t file_writer::size(error_code_ptr ec) const
    {
        return impl_().size(ec);
    }
    JIO_INLINE void file_writer::sync(error_code_ptr ec)
    {
        impl_().sync(ec);
    }
    JIO_INLINE size64_t file_writer::truncate(size64_t new_size, error_code_ptr ec)
    {
        return impl_().truncate(new_size, ec);
    }

    // file_device

    JIO_INLINE file_device::file_device(const path &file, open_mode mode, error_code_ptr close_ec)
        : file_device(
              detail::open_stream<detail::file_access::read_write>(file, mode, close_ec, nullptr))
    {
    }
    JIO_INLINE file_device::file_device(adopt_t, native_handle_type handle, error_code_ptr close_ec)
        : file_device(
              detail::adopt_stream<detail::file_access::read_write>(handle, close_ec, nullptr))
    {
    }
    JIO_INLINE std::expected<file_device, error_code> file_device::make(adopt_t,
                                                                        native_handle_type handle,
                                                                        error_code_ptr close_ec)
    {
        error_code ec;
        auto impl = detail::adopt_stream<detail::file_access::read_write>(handle, close_ec, &ec);
        if (!impl)
            return std::unexpected(ec);
        return file_device(std::move(impl));
    }
    JIO_INLINE file_device::file_device(std::unique_ptr<impl_type> impl) noexcept
        : m_impl(std::move(impl))
    {
        JIO_Expects_critical(m_impl != nullptr);
    }
    JIO_INLINE std::expected<file_device, error_code> file_device::make(const path &file,
                                                                        open_mode mode,
                                                                        error_code_ptr close_ec)
    {
        error_code ec;
        auto impl = detail::open_stream<detail::file_access::read_write>(file, mode, close_ec, &ec);
        if (!impl)
            return std::unexpected(ec);
        return file_device(std::move(impl));
    }
    JIO_INLINE file_device::file_device(file_device &&) noexcept = default;
    JIO_INLINE file_device &file_device::operator=(file_device &&) noexcept = default;
    JIO_INLINE file_device::~file_device() = default;

    JIO_INLINE native_handle_type file_device::native_handle() const noexcept
    {
        return impl_().native_handle();
    }
    JIO_INLINE file_device::impl_type &file_device::impl_() const noexcept
    {
        JIO_Expects_critical(m_impl);
        return *m_impl;
    }
    JIO_INLINE mutable_buffer file_device::read(mutable_buffer buf, error_code_ptr ec)
    {
        return impl_().read(buf, ec);
    }
    JIO_INLINE const_buffer file_device::write(const_buffer buf, error_code_ptr ec)
    {
        return impl_().write(buf, ec);
    }
    JIO_INLINE offset64_t file_device::offset(error_code_ptr ec) const
    {
        return impl_().offset(ec);
    }
    JIO_INLINE offset64_t file_device::seek(offset64_t off, error_code_ptr ec)
    {
        return impl_().seek(off, ec);
    }
    JIO_INLINE size64_t file_device::size(error_code_ptr ec) const
    {
        return impl_().size(ec);
    }
    JIO_INLINE bool file_device::is_eof(error_code_ptr ec) const
    {
        return impl_().is_eof(ec);
    }
    JIO_INLINE void file_device::sync(error_code_ptr ec)
    {
        impl_().sync(ec);
    }
    JIO_INLINE size64_t file_device::truncate(size64_t new_size, error_code_ptr ec)
    {
        return impl_().truncate(new_size, ec);
    }
} // namespace jio

#undef JIO_INLINE
