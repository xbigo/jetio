#pragma once

// A path as the system takes it. The conversion is one conversion, and no concatenation: to join
// two native paths, convert both to a path, join them and convert back. A path that is not
// normalized (one that has a `.`, or a `..` that follows a name) is not converted. To place a
// path of the outside below a directory, see scope_to. On Windows the text is UTF-16 and the rules
// of volumes are those of windows_path.hpp.

#include <jio/error.hpp>
#include <jio/path.hpp>
#include <jio/std/contract.hpp>
#include <jio/std/string.hpp>
#include <jio/std/string_view.hpp>

#include <string_view>

#if defined(_WIN32)
#include <jio/windows_path.hpp>
#endif

namespace jio
{
#if defined(_WIN32)
    static_assert(sizeof(wchar_t) == 2);

    /// Windows: the text for the system, in UTF-16, see to_windows.
    /// @pre p.is_normalized() (critical)
    /// @throws if ec is null and the path cannot be converted
    [[nodiscard]] inline wstring to_native(const path &p, error_code_ptr ec = nullptr)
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
    /// POSIX: the path itself, which is the string of the system, with no copy; no decoding. It
    /// cannot fail, and ec, which has the place of the other platforms, is cleared.
    /// @return the text of the path, terminated
    /// @pre p.is_normalized() (critical)
    [[nodiscard]] inline nt_string_view to_native(const path &p,
                                                  error_code_ptr ec = nullptr) noexcept
    {
        JIO_Expects_critical(p.is_normalized());
        clear_error(ec);
        return nt_string_view(p.str());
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
