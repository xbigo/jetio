#pragma once

// A path as the system takes it. The conversion is one conversion, and no concatenation: to join
// two native paths, convert both to a path, join them and convert back. A path that is not
// normalized (one that has a `.`, or a `..` that follows a name) is not converted. To place a
// path of the outside below a directory, see scope_to. For the rules of Windows (volumes, `\`,
// UTF-16) see docs/design/path.md; they are not implemented yet.

#include <jio/error.hpp>
#include <jio/path.hpp>
#include <jio/std/string_view.hpp>

namespace jio
{
    /// POSIX: the path itself, which is the string of the system, with no copy; no decoding.
    /// @return the text of the path, terminated; it is empty (and ec is set) if the path is not
    ///         normalized
    /// @throws invalid_path if ec is null and the path is not normalized
    [[nodiscard]] inline nt_string_view to_native(const path &p, error_code_ptr ec = nullptr)
    {
        clear_error(ec);
        if (!p.is_normalized())
        {
            set_error_or_throw<invalid_path>(ec, std::errc::invalid_argument,
                                             "only a normalized path is converted");
            return {};
        }
        return nt_string_view(p.str());
    }
} // namespace jio
