#pragma once

// A path as the system takes it. The conversion is one conversion, and no concatenation: to join
// two native paths, convert both to a path, join them and convert back. A path that is not
// normalized (one that has a `.`, or a `..` that follows a name) is not converted. To place a
// path of the outside below a directory, see scope_to. On Windows the text is UTF-16 and the rules
// of volumes are those of windows.hpp.

#include <jio/error.hpp>
#include <jio/path/path.hpp>
#include <jio/std/contract.hpp>
#include <jio/std/string.hpp>

#include <string>
#include <string_view>

#if defined(_WIN32)
#include <jio/path/windows.hpp>
#endif

namespace jio
{
#if defined(_WIN32)
    static_assert(sizeof(wchar_t) == 2);

    /// Windows: the text for the system, in UTF-16, see to_windows. It is a std::wstring, for
    /// what is outside of jio.
    /// @pre p.is_normalized() (critical)
    /// @throws if ec is null and the path cannot be converted
    [[nodiscard]] inline std::wstring to_native(const path &p, error_code_ptr ec = nullptr)
    {
        return to_windows<wchar_t>(p, ec);
    }

    /// Windows: the path of a text of the system, see from_windows.
    /// @throws if ec is null and the text cannot be converted
    [[nodiscard]] inline path from_native(std::wstring_view text,
                                          path_flags flags = path_flags::standard,
                                          error_code_ptr ec = nullptr)
    {
        return from_windows(text, flags, ec);
    }
#else
    /// POSIX: the text of the path, which is the string of the system; no decoding. It cannot
    /// fail, and ec, which has the place of the other platforms, is cleared.
    /// @return a copy, which is for what is outside of jio: std::string, terminated
    /// @pre p.is_normalized() (critical)
    [[nodiscard]] inline std::string to_native(const path &p, error_code_ptr ec = nullptr)
    {
        JIO_Expects_critical(p.is_normalized());
        clear_error(ec);
        return std::string(std::string_view(p.str()));
    }

    /// POSIX: the path of the bytes of the system, which have to be UTF-8 as the constructor of a
    /// path asks.
    /// @throws if ec is null and the bytes are not a path for `flags`
    [[nodiscard]] inline path from_native(std::string_view bytes,
                                          path_flags flags = path_flags::standard,
                                          error_code_ptr ec = nullptr)
    {
        return path(string(bytes), flags, ec);
    }
#endif
} // namespace jio
