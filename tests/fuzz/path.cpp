// Properties of the paths that come out of any text: they hold for every one that is made.
#include <jio/jio.hpp>
#include <jio/path/windows.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace
{
    using namespace jio;

    void require(bool property)
    {
        if (!property)
            __builtin_trap();
    }

    std::vector<std::string> elements_of(path_view p)
    {
        std::vector<std::string> out;
        for (const path_view element : p)
            out.emplace_back(std::string_view(element.str()));
        return out;
    }

    void check(const path &p)
    {
        require(p.is_normalized() == path_view(p).is_normalized()); // the flag is the scan

        // no empty element, and walking back is walking forward, reversed
        auto forward = elements_of(p);
        for (const auto &element : forward)
            require(!element.empty());
        std::vector<std::string> backward;
        for (auto it = p.end(); it != p.begin();)
            backward.emplace_back(std::string_view((*--it).str()));
        require(std::vector<std::string>(forward.rbegin(), forward.rend()) == backward);

        // a path is the fold of its elements
        path folded;
        for (const path_view element : p)
            folded = element.is_root() ? path(path_view(element)) : (folded / element).to_path();
        require(folded == p);

        // normalize is idempotent and gives a normalized path
        const path normal = p.normalize();
        require(normal.is_normalized() && normal.normalize() == normal);
        if (p.is_normalized())
            require(normal == p);

        // a path of a view of its own has what it should
        const path_view name = p.filename();
        require(std::string_view(p.stem().str()).size() +
                    std::string_view(p.extension().str()).size() ==
                std::string_view(name.str()).size());
        require(p.starts_with(p) && p.starts_with(path()) && p.starts_with(p.parent()));
        if (!p.empty() && !p.is_root())
        {
            require(p.strip_prefix(p.parent()) == name);
            if (p.is_normalized())
                require((p.parent() / name).to_path() == p);
            if (p.is_normalized())
                require(p.relative_to(p)->empty());
        }
        else
        {
            require(p.parent() == p);
        }

        // what is replaced by itself is not changed
        if (p.is_normalized() && !p.empty() && !p.is_root())
        {
            require(p.replace_prefix(p.parent(), p.parent()) == p);
            require(p.replace_filename(p.filename()) == p);
            require(p.replace_extension(p.extension()) == p);
            // a stem is a name that is not `.` or `..` (or is the name): what is put in its place
            // keeps the path normalized
            const auto ext = p.extension();
            if (!ext.empty())
                require(!std::ranges::all_of(std::string_view(p.stem().str()),
                                             [](char c) { return c == '.'; }));
            require(p.replace_extension(path()).is_normalized());
            require(p.replace_extension(".x"_path).is_normalized());
            require(p.replace_extension("."_path).is_normalized());
            require(p.replace_prefix(p, p) == p);
        }

        // a path that has a text for Windows gets back from it
        if (p.is_normalized())
        {
            error_code ec;
            const auto wide = to_windows<char16_t>(p, &ec);
            if (!ec)
                require(from_windows(std::u16string_view(wide)) == p);
        }

        // scopable is normalized and has no `..`; below a base it stays there
        const path base = path(string("/base"));
        if (p.scopable())
        {
            const path scoped = p.scope_to(base);
            require(scoped.is_normalized() && scoped.starts_with(base));
        }
    }
} // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t *data, std::size_t length)
{
    // the same bytes as UTF-16 units: a path that is made is normalized, and is converted back
    // to the same path
    {
        std::u16string units(length / 2, u'\0');
        for (std::size_t i = 0; i < units.size(); ++i)
            units[i] = static_cast<char16_t>(data[2 * i] | (data[2 * i + 1] << 8));
        jio::error_code ec;
        const jio::path p =
            jio::from_windows(std::u16string_view(units), jio::path_flags::standard, &ec);
        if (ec)
        {
            require(p.empty());
        }
        else
        {
            require(p.is_normalized());
            const auto wide = jio::to_windows<char16_t>(p, &ec);
            if (!ec)
                require(jio::from_windows(std::u16string_view(wide)) == p);
        }
    }
    const std::string_view text(reinterpret_cast<const char *>(data), length);
    for (const jio::path_flags flags : {jio::path_flags::none, jio::path_flags::merge_separators,
                                        jio::path_flags::normalize, jio::path_flags::standard})
    {
        jio::error_code ec;
        const jio::path p(jio::string(text), flags, &ec);
        if (ec)
        {
            require(p.empty());
            continue;
        }
        check(p);
        // the standard flags give a path with nothing to take away
        if (flags == jio::path_flags::standard)
            require(p.is_normalized());
    }
    return 0;
}
