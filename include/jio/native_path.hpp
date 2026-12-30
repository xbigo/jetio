#pragma once

// A path as the system takes it. The conversion is one conversion, and no concatenation: to join
// two native paths, convert both to a path, join them and convert back. A path that is not
// normalized (one that has a `.`, or a `..` that follows a name) is not converted. To place a
// path of the outside below a directory, see scope_to. For the rules of Windows (volumes, `\`,
// UTF-16) see docs/design/path.md; they are not implemented yet.

#include <jio/path.hpp>
#include <jio/std/contract.hpp>
#include <jio/std/string_view.hpp>

#if defined(_WIN32)
#error "to_native is not implemented for Windows yet"
#endif

namespace jio
{
    /// POSIX: the path itself, which is the string of the system, with no copy; no decoding.
    /// @return the text of the path, terminated
    /// @pre p.is_normalized() (critical)
    [[nodiscard]] inline nt_string_view to_native(const path &p) noexcept
    {
        JIO_Expects_critical(p.is_normalized());
        return nt_string_view(p.str());
    }
} // namespace jio
