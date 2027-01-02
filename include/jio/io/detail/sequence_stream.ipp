#pragma once

// The implementation of sequence_stream.hpp: included by the header with JIO_HEADER_ONLY,
// otherwise by src/sequence_stream.cpp only.

#include <jio/io/sequence_stream.hpp>

#if defined(_WIN32)
#include <jio/io/detail/sequence_stream_windows.ipp>
#else
#include <jio/io/detail/sequence_stream_posix.ipp>
#endif

#ifdef JIO_HEADER_ONLY
#define JIO_INLINE inline
#else
#define JIO_INLINE
#endif

namespace jio
{

    JIO_INLINE sequence_reader::sequence_reader(adopt_t, native_handle_type handle)
        : m_impl(detail::adopt_sequence<detail::file_access::read>(handle))
    {
    }
    JIO_INLINE sequence_reader::sequence_reader(sequence_reader &&) noexcept = default;
    JIO_INLINE sequence_reader &sequence_reader::operator=(sequence_reader &&) noexcept = default;
    JIO_INLINE sequence_reader::~sequence_reader() = default;
    JIO_INLINE void sequence_reader::close(error_code_ptr ec)
    {
        const auto impl = std::move(m_impl);
        if (impl)
            impl->close(ec);
        else
            clear_error(ec);
    }

    JIO_INLINE native_handle_type sequence_reader::native_handle() const noexcept
    {
        return impl_().native_handle();
    }
    JIO_INLINE sequence_reader::impl_type &sequence_reader::impl_() const noexcept
    {
        JIO_Expects_critical(m_impl);
        return *m_impl;
    }

    JIO_INLINE mutable_buffer sequence_reader::read(mutable_buffer buf, error_code_ptr ec)
    {
        return impl_().read(buf, ec);
    }

    JIO_INLINE sequence_writer::sequence_writer(adopt_t, native_handle_type handle)
        : m_impl(detail::adopt_sequence<detail::file_access::write>(handle))
    {
    }
    JIO_INLINE sequence_writer::sequence_writer(sequence_writer &&) noexcept = default;
    JIO_INLINE sequence_writer &sequence_writer::operator=(sequence_writer &&) noexcept = default;
    JIO_INLINE sequence_writer::~sequence_writer() = default;
    JIO_INLINE void sequence_writer::close(error_code_ptr ec)
    {
        const auto impl = std::move(m_impl);
        if (impl)
            impl->close(ec);
        else
            clear_error(ec);
    }

    JIO_INLINE native_handle_type sequence_writer::native_handle() const noexcept
    {
        return impl_().native_handle();
    }
    JIO_INLINE sequence_writer::impl_type &sequence_writer::impl_() const noexcept
    {
        JIO_Expects_critical(m_impl);
        return *m_impl;
    }

    JIO_INLINE const_buffer sequence_writer::write(const_buffer buf, error_code_ptr ec)
    {
        return impl_().write(buf, ec);
    }

    JIO_INLINE sequence_device::sequence_device(adopt_t, native_handle_type handle)
        : m_impl(detail::adopt_sequence<detail::file_access::read_write>(handle))
    {
    }
    JIO_INLINE sequence_device::sequence_device(sequence_device &&) noexcept = default;
    JIO_INLINE sequence_device &sequence_device::operator=(sequence_device &&) noexcept = default;
    JIO_INLINE sequence_device::~sequence_device() = default;
    JIO_INLINE void sequence_device::close(error_code_ptr ec)
    {
        const auto impl = std::move(m_impl);
        if (impl)
            impl->close(ec);
        else
            clear_error(ec);
    }

    JIO_INLINE native_handle_type sequence_device::native_handle() const noexcept
    {
        return impl_().native_handle();
    }
    JIO_INLINE sequence_device::impl_type &sequence_device::impl_() const noexcept
    {
        JIO_Expects_critical(m_impl);
        return *m_impl;
    }

    JIO_INLINE mutable_buffer sequence_device::read(mutable_buffer buf, error_code_ptr ec)
    {
        return impl_().read(buf, ec);
    }

    JIO_INLINE const_buffer sequence_device::write(const_buffer buf, error_code_ptr ec)
    {
        return impl_().write(buf, ec);
    }
} // namespace jio

#undef JIO_INLINE
