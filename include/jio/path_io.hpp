#pragma once

// Output of paths: operator<< and std::format write the text, as a string, not the elements, which
// a path being a range would otherwise make of it. Apart from the path for the reason that
// string_io.hpp is apart from the string.

#include <jio/path.hpp>

#include <format>
#include <ostream>
#include <string_view>

namespace jio
{
    inline std::ostream &operator<<(std::ostream &os, path_view p)
    {
        return os << std::string_view(p.str());
    }
} // namespace jio

template <> struct std::formatter<jio::path_view, char> : std::formatter<std::string_view, char>
{
    template <typename FormatContext> auto format(jio::path_view p, FormatContext &ctx) const
    {
        return std::formatter<std::string_view, char>::format(std::string_view(p.str()), ctx);
    }
};

template <> struct std::formatter<jio::path, char> : std::formatter<jio::path_view, char>
{
};
