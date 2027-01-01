#pragma once

// The rules of Windows for paths, as string algorithms for every platform: they are called on
// Windows only (see native_path.hpp), and the other platforms can test them. The text is UTF-16
// in a type of two bytes (char16_t, and wchar_t on Windows); the conversion to and from UTF-8
// is the one of utf8.hpp, which refuses what is not well formed (a lone surrogate), as the
// constructor of a path refuses what is not UTF-8.
//
// A volume is the first names of an absolute path: `C:\x` is `/C:/x`, and `\\server\share\x` is
// `/<unc>/server/share/x`, `<unc>` being what no name can be on Windows. Not converted, since
// they depend on the current directory or are not the names of a file system: `C:x` (relative
// to the drive), `\x` (no drive), `\\?\` and `\\.\`. A name is refused when it would be
// ambiguous: one that has a `\` or a `:` (a stream, or a drive), and one that is a device
// (`NUL`, `COM1`, `CON.txt`: what Windows 11 does with the extension is not what older ones
// do). Not done: the characters that a name cannot have (`< > " | ? *`, and 1 to 31: the open of
// the system refuses them), the case of a drive letter (`c:` and `C:` are two paths here, and one
// drive there: the caller folds it), the length (a path of more than 260 units needs the system to
// be set so), and a name that ends with a dot or a space, which Windows drops.

#include <jio/error.hpp>
#include <jio/path.hpp>
#include <jio/std/string.hpp>
#include <jio/string_algo/utf8.hpp>

#include <algorithm>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace jio
{
    namespace detail
    {
        inline constexpr std::string_view windows_unc_name = "<unc>";

        constexpr bool is_ascii_letter(char c) noexcept
        {
            return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
        }

        /// A letter and a `:`.
        constexpr bool is_windows_drive_name(std::string_view name) noexcept
        {
            return name.size() == 2 && is_ascii_letter(name[0]) && name[1] == ':';
        }

        /// Whether `name`, in ASCII and ignoring the case, is `upper`, which is in capitals.
        constexpr bool equals_ignoring_case(std::string_view name, std::string_view upper) noexcept
        {
            if (name.size() != upper.size())
                return false;
            for (std::size_t i = 0; i < name.size(); ++i)
                if ((name[i] >= 'a' && name[i] <= 'z' ? name[i] - 'a' + 'A' : name[i]) != upper[i])
                    return false;
            return true;
        }

        /// A name that Windows takes for a device: CON, PRN, AUX, NUL, COM1 to COM9 and LPT1 to
        /// LPT9 (also with the superscripts 1, 2 and 3, matched as UTF-8 bytes), CONIN$ and
        /// CONOUT$, in any case, with anything after a dot (the base is up to the first dot) and
        /// with spaces after the base.
        constexpr bool is_windows_device_name(std::string_view name) noexcept
        {
            std::string_view base = name.substr(0, name.find('.'));
            while (!base.empty() && base.back() == ' ')
                base.remove_suffix(1);
            if (base.size() == 3)
                return equals_ignoring_case(base, "CON") || equals_ignoring_case(base, "PRN") ||
                       equals_ignoring_case(base, "AUX") || equals_ignoring_case(base, "NUL");
            if (base.size() >= 4)
            {
                const std::string_view head = base.substr(0, 3);
                if (equals_ignoring_case(head, "COM") || equals_ignoring_case(head, "LPT"))
                {
                    const std::string_view number = base.substr(3);
                    return (number.size() == 1 && number[0] >= '1' && number[0] <= '9') ||
                           number == "\xc2\xb9" || number == "\xc2\xb2" || number == "\xc2\xb3";
                }
            }
            return equals_ignoring_case(base, "CONIN$") || equals_ignoring_case(base, "CONOUT$");
        }

        /// A name that is converted: no `\`, no `:`, no device.
        constexpr bool is_windows_name(std::string_view name) noexcept
        {
            return name.find_first_of("\\:") == std::string_view::npos &&
                   !is_windows_device_name(name);
        }

        /// The server or the share of a network path: a name, and not what \\?\ and \\.\ are made
        /// of.
        constexpr bool is_windows_network_name(std::string_view part) noexcept
        {
            return !part.empty() && part != "." && part != ".." && part != "?" &&
                   part.find_first_of("\\/:") == std::string_view::npos;
        }

        /// Whether every surrogate of the text has its pair.
        template <typename Unit> constexpr bool is_utf16(std::basic_string_view<Unit> text) noexcept
        {
            for (std::size_t i = 0; i < text.size(); ++i)
            {
                const auto unit = static_cast<std::uint16_t>(text[i]);
                if (unit >= 0xdc00 && unit <= 0xdfff)
                    return false;
                if (unit >= 0xd800 && unit <= 0xdbff)
                {
                    if (i + 1 == text.size())
                        return false;
                    const auto next = static_cast<std::uint16_t>(text[++i]);
                    if (next < 0xdc00 || next > 0xdfff)
                        return false;
                }
            }
            return true;
        }

        template <typename Unit>
        concept windows_unit = std::integral<Unit> && sizeof(Unit) == 2;

        constexpr bool is_windows_separator(char c) noexcept
        {
            return c == '\\' || c == '/';
        }
    } // namespace detail

    /// The text of a path for Windows: `\` for the separator, `C:\x` for `/C:/x`, `\\server\share`
    /// for `/<unc>/server/share`, a relative path as it is. The root of a volume ends with a `\`
    /// (`C:\`), since `C:` is the current directory of the drive.
    /// @return the text; empty, with ec set, if the path cannot be converted: an absolute path
    ///         without a volume (`/x`, `/`), a name that is refused, an incomplete `/<unc>`, a
    ///         character that UTF-16 cannot hold (the UTF-8 of the library reads up to 31 bits)
    /// @pre p.is_normalized() (critical)
    /// @throws if ec is null and the path cannot be converted
    template <detail::windows_unit Unit>
    [[nodiscard]] basic_string<Unit> to_windows(const path &p, error_code_ptr ec = nullptr)
    {
        JIO_Expects_critical(p.is_normalized());
        clear_error(ec);
        const auto refuse = [&](const char *why)
        {
            set_error_or_throw<invalid_path>(ec, std::errc::invalid_argument, why);
            return basic_string<Unit>();
        };

        std::string text; // UTF-8, with the separators of Windows
        auto name = p.relative_part().begin();
        const auto end = p.relative_part().end();
        if (p.is_absolute())
        {
            if (name == end)
                return refuse("the path has no volume");
            const std::string_view first((*name).str());
            ++name;
            if (detail::is_windows_drive_name(first))
            {
                text.append(first).push_back('\\');
            }
            else if (first == detail::windows_unc_name)
            {
                text = "\\\\";
                for (const char *what : {"the path has no server", "the path has no share"})
                {
                    if (name == end)
                        return refuse(what);
                    const std::string_view part((*name).str());
                    if (!detail::is_windows_network_name(part))
                        return refuse("the server and the share of a network path are names");
                    text.append(part).push_back('\\');
                    ++name;
                }
            }
            else
            {
                return refuse("the path has no volume");
            }
        }
        const std::size_t volume = text.size();
        for (; name != end; ++name)
        {
            const std::string_view part((*name).str());
            if (!detail::is_windows_name(part))
                return refuse("a name of the path cannot be converted");
            text.append(part).push_back('\\');
        }
        if (text.size() > volume)
            text.pop_back();

        std::basic_string<Unit> wide;
        utf8::decode_string(text, wide, ec); // UTF-8 reads more than UTF-16 can hold
        // and a surrogate that UTF-8 reads (as one code point) is a lone one in UTF-16
        if (!has_error(ec) && !detail::is_utf16(std::basic_string_view<Unit>(wide)))
            return refuse("the path has a character that UTF-16 cannot hold");
        if (has_error(ec))
            return {};
        return basic_string<Unit>(std::basic_string_view<Unit>(wide));
    }

    /// The path of a text of Windows: `\` and `/` are separators, `C:\x` is `/C:/x`,
    /// `\\server\share\x` is `/<unc>/server/share/x`. `flags` is what the constructor of a path
    /// takes, for the names after the volume: `..` does not go above the root of the volume.
    /// @return the path; empty, with ec set, if the text cannot be converted: not UTF-16 (a lone
    ///         surrogate), a volume that is not complete or not supported (see the head of this
    ///         file), a `:` in a name, a text that the flags refuse
    /// @throws if ec is null and the text cannot be converted
    template <detail::windows_unit Unit>
    [[nodiscard]] path from_windows(std::basic_string_view<Unit> text,
                                    path_flags flags = path_flags::standard,
                                    error_code_ptr ec = nullptr)
    {
        clear_error(ec);
        const auto refuse = [&](const char *why)
        {
            set_error_or_throw<invalid_path>(ec, std::errc::invalid_argument, why);
            return path();
        };

        std::string utf8_text;
        utf8::encode_string(text, utf8_text, ec);
        if (has_error(ec))
            return path();

        const std::string_view all(utf8_text);
        std::string volume; // the first names of the path, empty if there is none
        std::string_view rest = all;
        if (all.size() >= 2 && detail::is_windows_separator(all[0]) &&
            detail::is_windows_separator(all[1]))
        {
            std::string_view after = all.substr(2);
            if (!after.empty() && (after[0] == '?' || after[0] == '.') &&
                (after.size() == 1 || detail::is_windows_separator(after[1])))
                return refuse("a path of the namespace of the devices is not converted");
            const std::size_t end_of_server = after.find_first_of("\\/");
            if (end_of_server == std::string_view::npos)
                return refuse("a network path has a share");
            const std::string_view server = after.substr(0, end_of_server);
            after.remove_prefix(end_of_server + 1);
            const std::size_t end_of_share = after.find_first_of("\\/");
            const std::string_view share = after.substr(0, end_of_share);
            if (!detail::is_windows_network_name(server) || !detail::is_windows_network_name(share))
                return refuse("the server and the share of a network path are names");
            volume = "/" + std::string(detail::windows_unc_name) + "/" + std::string(server) + "/" +
                     std::string(share);
            rest = end_of_share == std::string_view::npos ? std::string_view()
                                                          : after.substr(end_of_share);
        }
        else if (!all.empty() && detail::is_windows_separator(all[0]))
        {
            return refuse("the path has no volume");
        }
        else if (all.size() >= 2 && detail::is_ascii_letter(all[0]) && all[1] == ':')
        {
            if (all.size() == 2 || !detail::is_windows_separator(all[2]))
                return refuse("a path relative to a drive depends on the current directory");
            volume = "/" + std::string(all.substr(0, 2));
            rest = all.substr(2);
        }
        if (rest.find(':') != std::string_view::npos)
            return refuse("a name of the path cannot have a colon");

        std::string names(rest);
        std::ranges::replace(names, '\\', '/');
        if (volume.empty())
            return path(string(names), flags, ec);

        // the names below the root of the volume, which has no parent: `..` stays there
        const path below(string(names.empty() ? std::string("/") : names), flags, ec);
        if (has_error(ec))
            return path();
        if (!below.is_root())
            volume.append(std::string_view(below.str()));
        return path(string(volume), path_flags::none, ec);
    }
} // namespace jio
