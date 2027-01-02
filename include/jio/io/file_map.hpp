#pragma once

// Devices over files, as maps: a view is a part of the file mapped into memory, so the bytes are
// read and written in place.
//   file_rd_map   [ read_map ] [ sizer ]
//   file_wr_map   [ write_map ] [ sizer, syncer, truncater ]
//   file_map      both of them
// and the views they give, file_rd_view and file_wr_view, which have address().
//
// A map has no offset and reads nothing itself: it is opened like a file device (the same
// constructors, `make`, `adopt` and `native_handle()`, see file_stream.hpp), and
// gives views. A view is a value of its own, and does not depend on the map that gave it: it
// stays valid after the map is destroyed (the mapping is the view's). The moved from map is the
// state of a moved from file device. A view that was moved from, or made by default, is empty.
//
// What the caller has to see to, and is not checked: the file is not made shorter while a view
// of it is alive, by the same process (`truncate` of a map, or another device) or another, since
// a read or write of the bytes past the end of the file is not an error but a fault of the
// process (SIGBUS; an access violation on Windows). This holds for every mapping of a file, so
// a file that others may change is read with a file device. `view_wr` makes the file longer if
// its range ends beyond the end; the new bytes are zero. It maps the file as shared, so what is
// written reaches the file without a call, and is seen by the devices of the file; `sync` makes
// it durable where the system does so for a mapped file (Linux), which is not promised elsewhere.
//
// The implementation is private to the library, and with JIO_HEADER_ONLY it is included.

#include <jio/error.hpp>
#include <jio/io/file_stream.hpp>
#include <jio/io/native_handle.hpp>
#include <jio/iocore.hpp>
#include <jio/offset.hpp>
#include <jio/path/path.hpp>

#include <concepts>
#include <cstddef>
#include <expected>
#include <utility>

namespace jio
{
    namespace detail
    {
        /// A part of a file in memory, unmapped by the destructor. Empty by default, and when
        /// moved from. What the views are made of: they see it as the buffer they give.
        class mapping
        {
        public:
            mapping() noexcept = default;
            mapping(mapping &&other) noexcept;
            mapping &operator=(mapping &&other) noexcept;
            ~mapping();

            /// Maps `rng`, shared, for reading or for reading and writing. An empty range, and an
            /// error, give an empty mapping.
            /// @pre rng.end is known, and rng.end - rng.begin is in std::size_t
            static mapping map(native_handle_type handle, offset64_range rng, bool writable,
                               error_code_ptr ec);

            /// The memory of the range that was mapped, as `const_buffer`, or as `mutable_buffer`
            /// if it was mapped for writing.
            template <typename Buffer>
                requires std::same_as<Buffer, const_buffer> || std::same_as<Buffer, mutable_buffer>
            [[nodiscard]] Buffer buffer() const noexcept
            {
                return m_bytes;
            }

        private:
            mutable_buffer m_bytes;
            std::size_t m_before{0}; // what the system mapped starts this far before the bytes,
                                     // at a multiple of its granularity
        };
    } // namespace detail

    /// The bytes of a part of a file, to read.
    class file_rd_view
    {
    public:
        file_rd_view() noexcept = default;
        explicit file_rd_view(detail::mapping mapped) noexcept : m_mapping(std::move(mapped)) {}

        /// Unmaps the bytes; the view is moved from after it.
        void close(error_code_ptr ec = nullptr) noexcept
        {
            m_mapping = detail::mapping{};
            clear_error(ec);
        }

        [[nodiscard]] const_buffer address() const noexcept
        {
            return m_mapping.buffer<const_buffer>();
        }

    private:
        detail::mapping m_mapping;
    };

    /// The bytes of a part of a file, to read and write.
    class file_wr_view
    {
    public:
        file_wr_view() noexcept = default;
        explicit file_wr_view(detail::mapping mapped) noexcept : m_mapping(std::move(mapped)) {}

        /// Unmaps the bytes; the view is moved from after it.
        void close(error_code_ptr ec = nullptr) noexcept
        {
            m_mapping = detail::mapping{};
            clear_error(ec);
        }

        [[nodiscard]] mutable_buffer address() const noexcept
        {
            return m_mapping.buffer<mutable_buffer>();
        }

    private:
        detail::mapping m_mapping;
    };

    /// Maps a file to read.
    class file_rd_map
    {
    public:
        /// Opens the file, which must exist.
        /// @pre file.is_normalized() (critical)
        /// @throws if it cannot be opened
        explicit file_rd_map(const path &file);
        [[nodiscard]] static std::expected<file_rd_map, error_code> make(const path &file);
        /// Takes the open file `handle`, see file_stream.hpp.
        /// @throws if the handle is not of a file that has a position
        explicit file_rd_map(adopt_t, native_handle_type handle);
        [[nodiscard]] static std::expected<file_rd_map, error_code> make(adopt_t,
                                                                         native_handle_type handle);
        file_rd_map(file_rd_map &&) noexcept = default;
        file_rd_map &operator=(file_rd_map &&) noexcept = default;
        ~file_rd_map() = default;

        /// Closes the file, see file_reader::close. The views that were made stay valid.
        void close(error_code_ptr ec = nullptr) { m_file.close(ec); }

        /// @pre is_valid_range(rng)
        /// @return the bytes of `rng`, up to the end of the file if its end is unknown. Reports
        ///         errc::invalid_argument, and gives an empty view, if the range is beyond the
        ///         end of the file or the file has no size (it is not a regular file),
        ///         errc::value_too_large if it does not fit in memory, and the error of the
        ///         system if it cannot be mapped.
        file_rd_view view_rd(offset64_range rng, error_code_ptr ec = nullptr) const;
        size64_t size(error_code_ptr ec = nullptr) const;
        [[nodiscard]] native_handle_type native_handle() const noexcept;

    private:
        explicit file_rd_map(file_reader file) noexcept;
        file_reader m_file;
    };

    /// Maps a file to write. The file is opened for reading as well, which the system needs.
    class file_wr_map
    {
    public:
        /// @pre file.is_normalized() (critical)
        /// @throws if the file cannot be opened
        explicit file_wr_map(const path &file, open_mode mode, open_flags flags = open_flags::none);
        [[nodiscard]] static std::expected<file_wr_map, error_code> make(
            const path &file, open_mode mode, open_flags flags = open_flags::none);
        /// Takes the open file `handle`, see file_stream.hpp: it is open for reading and writing.
        /// @throws if the handle is not of a file that has a position
        explicit file_wr_map(adopt_t, native_handle_type handle);
        [[nodiscard]] static std::expected<file_wr_map, error_code> make(adopt_t,
                                                                         native_handle_type handle);
        file_wr_map(file_wr_map &&) noexcept = default;
        file_wr_map &operator=(file_wr_map &&) noexcept = default;
        ~file_wr_map() = default;

        /// Closes the file, see file_reader::close. The views that were made stay valid.
        void close(error_code_ptr ec = nullptr) { m_file.close(ec); }

        /// As view_rd, and the file becomes as long as the end of `rng` if it was shorter.
        /// @pre is_valid_range(rng)
        file_wr_view view_wr(offset64_range rng, error_code_ptr ec = nullptr);
        size64_t size(error_code_ptr ec = nullptr) const;
        void sync(error_code_ptr ec = nullptr);
        /// @return the size afterwards; on an error the unchanged size
        size64_t truncate(size64_t new_size, error_code_ptr ec = nullptr);
        [[nodiscard]] native_handle_type native_handle() const noexcept;

    private:
        explicit file_wr_map(file_device file) noexcept;
        file_device m_file;
    };

    /// Maps a file to read and write.
    class file_map
    {
    public:
        /// @pre file.is_normalized() (critical)
        /// @throws if the file cannot be opened
        explicit file_map(const path &file, open_mode mode, open_flags flags = open_flags::none);
        [[nodiscard]] static std::expected<file_map, error_code> make(
            const path &file, open_mode mode, open_flags flags = open_flags::none);
        /// Takes the open file `handle`, see file_stream.hpp: it is open for reading and writing.
        /// @throws if the handle is not of a file that has a position
        explicit file_map(adopt_t, native_handle_type handle);
        [[nodiscard]] static std::expected<file_map, error_code> make(adopt_t,
                                                                      native_handle_type handle);
        file_map(file_map &&) noexcept = default;
        file_map &operator=(file_map &&) noexcept = default;
        ~file_map() = default;

        /// Closes the file, see file_reader::close. The views that were made stay valid.
        void close(error_code_ptr ec = nullptr) { m_file.close(ec); }

        /// @see file_rd_map::view_rd
        file_rd_view view_rd(offset64_range rng, error_code_ptr ec = nullptr) const;
        /// @see file_wr_map::view_wr
        file_wr_view view_wr(offset64_range rng, error_code_ptr ec = nullptr);
        size64_t size(error_code_ptr ec = nullptr) const;
        void sync(error_code_ptr ec = nullptr);
        /// @return the size afterwards; on an error the unchanged size
        size64_t truncate(size64_t new_size, error_code_ptr ec = nullptr);
        [[nodiscard]] native_handle_type native_handle() const noexcept;

    private:
        explicit file_map(file_device file) noexcept;
        file_device m_file;
    };
} // namespace jio

#ifdef JIO_HEADER_ONLY
#include <jio/io/detail/file_map.ipp>
#endif
