#pragma once

// Temporary files: a file that is made with a name that is not in use, in the directory of the
// system for them or in another, and that is removed when it is closed or destroyed (the flag
// open_flags::remove_on_close, see file_stream.hpp). `temp_file` throws, `make_temp_file` gives
// a std::expected; both give the device and the name.

#include <jio/error.hpp>
#include <jio/io/file_stream.hpp>
#include <jio/path/native.hpp>
#include <jio/path/path.hpp>

#include <cstdint>
#include <expected>
#include <filesystem>
#include <random>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

namespace jio
{
    namespace detail
    {
        inline std::string unique_temp_name(std::string_view prefix)
        {
            static constexpr char digits[] = "0123456789abcdef";
            std::random_device random;
            std::string name(prefix);
            name += '-';
            for (int i = 0; i < 2; ++i)
                for (auto bits = static_cast<std::uint32_t>(random()), n = 0u; n < 8;
                     ++n, bits >>= 4)
                    name += digits[bits & 0xf];
            return name;
        }
    } // namespace detail

    /// The directory of the system for temporary files.
    /// @throws if ec is null and the system has none
    [[nodiscard]] inline path temp_directory(error_code_ptr ec = nullptr)
    {
        std::error_code fs_ec;
        const auto directory = std::filesystem::temp_directory_path(fs_ec);
        if (fs_ec)
        {
            set_error_or_throw(ec, fs_ec);
            return path{};
        }
        clear_error(ec);
        return from_native(directory.native());
    }

    /// A new file, open for reading and writing, with the name of `prefix` and random digits that
    /// no file has in `directory`, which must exist. The file is removed when the device is
    /// closed or destroyed (the system does it at the close: the name stays valid for others to
    /// open until then).
    /// @pre directory.is_normalized() (critical), and `prefix` is a name without separators
    /// @return the device and the name of the file
    [[nodiscard]] inline std::expected<std::pair<file_device, path>, error_code> make_temp_file(
        const path &directory, std::string_view prefix = "jio")
    {
        constexpr int attempts = 100;
        error_code last;
        for (int i = 0; i < attempts; ++i)
        {
            path name(directory / from_native(detail::unique_temp_name(prefix)));
            auto device =
                file_device::make(name, open_mode::create_new, open_flags::remove_on_close);
            if (device)
                return std::pair<file_device, path>(std::move(*device), std::move(name));
            last = device.error();
            if (last != std::errc::file_exists)
                break;
        }
        return std::unexpected(last);
    }

    /// In the temporary directory of the system.
    [[nodiscard]] inline std::expected<std::pair<file_device, path>, error_code> make_temp_file(
        std::string_view prefix = "jio")
    {
        error_code ec;
        const path directory = temp_directory(&ec);
        if (ec)
            return std::unexpected(ec);
        return make_temp_file(directory, prefix);
    }

    /// As make_temp_file, giving the error as an exception.
    /// @throws if the file cannot be made
    [[nodiscard]] inline std::pair<file_device, path> temp_file(const path &directory,
                                                                std::string_view prefix = "jio")
    {
        auto made = make_temp_file(directory, prefix);
        if (!made)
            set_error_or_throw(nullptr, made.error());
        return std::move(*made);
    }

    /// In the temporary directory of the system.
    [[nodiscard]] inline std::pair<file_device, path> temp_file(std::string_view prefix = "jio")
    {
        return temp_file(temp_directory(), prefix);
    }
} // namespace jio
