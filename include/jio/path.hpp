#pragma once

// Paths. See docs/design/path.md.
//
// A path is a special kind of string, and the operations on it are string algorithms: it knows
// nothing of the file system or of the system (to_native, in native_path.hpp, is the only thing
// that does), of what the empty path means, or of what a `..` reaches: it is the text that is
// worked on. Its text is UTF-8, grammatical (no empty node) and normalized or not, and the
// separator is `/`.
//
//   path       owns the text, and keeps whether it is normalized (the path is immutable)
//   path_view  any part of the text of a path, cut at the boundary of a UTF-8 character; it
//              cannot be made of a string, only of a path or a path_view
//
// Both are bidirectional ranges of path_views, their elements, each of which is a path itself:
// the root `/` first if the path is absolute, then the names. A path is empty if it has no
// element, which is the empty string; the root has one element.
//
// A string comes in by the constructors of path only, a jio::string that the path keeps, checked
// (it is UTF-8 in structure, with no NUL, whatever the flags); and goes out by str(),
// as a view (nt_string_view for a path, nd_string_view for a view, whose end can be asked for being
// the end of the path). That nothing else sees a string is the point: the representation is not
// checked again.
//
// The operations are members of path_view, and path forwards to them (the ones that make a path
// are in path_view too, since they take the text of a path): is_absolute, is_root, is_normalized,
// scopable, parent, filename, stem, extension, relative_part, starts_with, strip_prefix,
// is_extension, normalize, relative_to, replace_prefix, replace_filename, replace_extension,
// scope_to, and `/` for the join of two paths.

#include <jio/error.hpp>
#include <jio/std/consteval.hpp>
#include <jio/std/contract.hpp>
#include <jio/std/string.hpp>
#include <jio/std/string_view.hpp>
#include <jio/std/string_view_concepts.hpp>
#include <jio/string_algo/utf8.hpp>

#include <algorithm>
#include <bit>
#include <compare>
#include <cstddef>
#include <cstdlib>
#include <functional>
#include <iterator>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace jio
{
    /// Thrown, when there is no error code, for a text that cannot be a path.
    struct invalid_path : exception
    {
        using exception::exception;
    };

    /// What the checked construction does with the text, besides checking that it is UTF-8 with no
    /// NUL, which nothing skips. The text kept is always grammatical: it has no empty node (`a//b`,
    /// `a/`). The flags decide what happens to the text that is not so, and to the text that is not
    /// normalized.
    enum class path_flags : unsigned
    {
        none = 0,             ///< an empty node is an error; `.` and `x/..` are kept
        merge_separators = 1, ///< an empty node is dropped: `a//b` is `a/b`, `a/` is `a`
        normalize = 2,        ///< `.` and `x/..` are dropped, see normalize
        standard = 3          ///< both
    };
    constexpr path_flags operator|(path_flags lhs, path_flags rhs) noexcept
    {
        return static_cast<path_flags>(static_cast<unsigned>(lhs) | static_cast<unsigned>(rhs));
    }
    constexpr bool has_flag(path_flags set, path_flags flag) noexcept
    {
        return (static_cast<unsigned>(set) & static_cast<unsigned>(flag)) != 0;
    }

    class path;
    class path_view;
    template <typename L> class path_concator;

    namespace detail
    {
        class path_iterator;

        // The iterators over a text are pointers, so those of the views of all kinds are the same
        // (the iterator of std::string_view is a class in some libraries).
        using text_iterator = const char *;

        constexpr text_iterator begin_of(std::string_view text) noexcept
        {
            return text.data();
        }
        constexpr text_iterator end_of(std::string_view text) noexcept
        {
            return text.data() + text.size();
        }

        constexpr bool is_absolute_text(std::string_view text) noexcept
        {
            return !text.empty() && text.front() == '/';
        }

        /// The part [first, last) of a text, of which the end can be read: it ends at a `/` or at
        /// the end of the text.
        constexpr nd_string_view part_of(text_iterator first, text_iterator last) noexcept
        {
            return nd_string_view(assume, std::string_view(first, last));
        }

        /// What a text of a path is: UTF-8 (see utf8::is_valid) with no NUL.
        constexpr bool is_valid_text(std::string_view text) noexcept
        {
            return utf8::is_valid(text) && !std::ranges::contains(text, '\0');
        }

        /// The start of the last element: after the last `/`, or the start of the text.
        constexpr text_iterator last_name_begin(std::string_view text) noexcept
        {
            return std::ranges::find(std::reverse_iterator(end_of(text)),
                                     std::reverse_iterator(begin_of(text)), '/')
                .base();
        }

        /// The start of the extension of a name, with its dot: the last `.` of the name, if there
        /// is a character that is not a dot before it (so `.bashrc`, `..`, `..x` and `...` have
        /// none, and the stem is never empty or made of dots); the end of the name if there is
        /// none. The extension of `a.` is `.`.
        constexpr text_iterator extension_begin(std::string_view name) noexcept
        {
            const text_iterator after =
                std::ranges::find(std::reverse_iterator(end_of(name)),
                                  std::reverse_iterator(begin_of(name)), '.')
                    .base();
            const text_iterator other =
                std::ranges::find_if(begin_of(name), end_of(name), [](char c) { return c != '.'; });
            if (after == begin_of(name) || other > after - 1)
                return end_of(name);
            return after - 1;
        }

        /// What can be put as an extension: nothing, or a `.` and then no `/`.
        constexpr bool is_extension_text(std::string_view text) noexcept
        {
            return text.empty() || (text.front() == '.' && !std::ranges::contains(text, '/'));
        }

        /// Whether a name between the separators is empty: `a//b`, a `/` at the end (the root
        /// excepted), a `/` more after the root.
        constexpr bool has_empty_node(std::string_view text) noexcept
        {
            text_iterator name = begin_of(text);
            if (is_absolute_text(text))
                ++name;
            if (name == end_of(text))
                return false;
            for (;;)
            {
                const text_iterator end = std::ranges::find(name, end_of(text), '/');
                if (name == end)
                    return true;
                if (end == end_of(text))
                    return false;
                name = end + 1;
            }
        }

        /// Normalized: no `.`, and no `..` that follows a name or the root; a relative path can
        /// start with `..`. The empty path and the root are normalized.
        /// @pre the text has no empty node
        constexpr bool is_normalized_text(std::string_view text) noexcept
        {
            const bool absolute = is_absolute_text(text);
            bool after_name = absolute;
            text_iterator name = begin_of(text) + (absolute ? 1 : 0);
            while (name != end_of(text))
            {
                const text_iterator end = std::ranges::find(name, end_of(text), '/');
                const std::string_view piece(name, end);
                if (piece == ".")
                    return false;
                if (piece != "..")
                    after_name = true;
                else if (after_name)
                    return false;
                if (end == end_of(text))
                    break;
                name = end + 1;
            }
            return true;
        }

        /// The text without its empty nodes and, with `normalize`, without `.` and `x/..`.
        /// A `..` that has no name before it is dropped for an absolute path (the root has no
        /// parent: `/..` is `/`), and kept for a relative one.
        inline string processed_text(std::string_view text, bool normalize)
        {
            const bool absolute = is_absolute_text(text);
            // The result is no longer than the text, and is its own stack of names.
            std::string result;
            result.reserve(text.size());
            if (absolute)
                result.push_back('/');
            const std::size_t root = result.size();
            text_iterator name = begin_of(text) + (absolute ? 1 : 0);
            while (name != end_of(text))
            {
                const text_iterator end = std::ranges::find(name, end_of(text), '/');
                const std::string_view piece(name, end);
                name = end == end_of(text) ? end : end + 1;
                if (piece.empty() || (normalize && piece == "."))
                    continue;
                if (normalize && piece == "..")
                {
                    const std::size_t last = result.find_last_of('/') + 1; // npos + 1 is 0
                    const bool has_name = last < result.size();
                    if (has_name && std::string_view(result).substr(last) != "..")
                    {
                        result.resize(last > root ? last - 1 : root);
                        continue;
                    }
                    if (absolute)
                        continue;
                }
                if (result.size() > root)
                    result.push_back('/');
                result.append(piece);
            }
            return string(std::string_view(result));
        }

        /// Only for a literal: a call that is not a constant expression is an error at compile
        /// time. Where the literal is not consteval (see JIO_CONSTEVAL_LITERAL), it is a call that
        /// terminates.
        [[noreturn]] inline void not_a_valid_path()
        {
            std::abort();
        }
    } // namespace detail

    /// The loosest type of a path: a part of the text of a path, see the head of this file.
    /// Assignment replaces the whole value.
    class path_view
    {
    public:
        using iterator = detail::path_iterator;
        using const_iterator = iterator;

        /// The empty path.
        constexpr path_view() noexcept = default;

        /// The whole text of a path.
        path_view(const path &whole) noexcept;

        // --- primitives -------------------------------------------------------------------
        constexpr nd_string_view str() const noexcept { return m_text; }
        constexpr bool empty() const noexcept { return m_text.empty(); }
        constexpr iterator begin() const noexcept;
        constexpr iterator end() const noexcept;

        // --- queries -----------------------------------------------------------------------

        /// @return true if the text starts with `/`
        [[nodiscard]] constexpr bool is_absolute() const noexcept
        {
            return detail::is_absolute_text(m_text);
        }

        /// @return true if the path is the root, `/`
        [[nodiscard]] constexpr bool is_root() const noexcept
        {
            return std::string_view(m_text) == "/";
        }

        /// @return whether the path is normalized: no `.`, and no `..` after a name or the root.
        ///         A path worked it out when it was made, so this is cheap for one.
        [[nodiscard]] constexpr bool is_normalized() const noexcept
        {
            return detail::is_normalized_text(m_text);
        }

        /// @return whether the path can be placed below any path without leaving it: it is
        ///         normalized, relative, and does not start with `..`. A path that is, has no `..`
        ///         at all.
        [[nodiscard]] constexpr bool scopable() const noexcept
        {
            const std::string_view text(m_text);
            return !is_absolute() && text != ".." && !text.starts_with("../") && is_normalized();
        }

        // --- parts -------------------------------------------------------------------------

        /// The path without its last element; the empty path for a relative path of one element,
        /// the root for an absolute path of one name. The root and the empty path are their own
        /// parent: repeating parent() ends at a fixed point.
        [[nodiscard]] constexpr path_view parent() const noexcept
        {
            if (m_text.empty() || is_root())
                return *this;
            const detail::text_iterator name = detail::last_name_begin(m_text);
            detail::text_iterator end = m_text.begin(); // no separator before: nothing left
            if (name != m_text.begin())
                end = name - 1 == m_text.begin() ? name : name - 1; // the root stays
            return view_(detail::part_of(m_text.begin(), end));
        }

        /// The last element, unless it is the root: then, and for the empty path, it is empty.
        [[nodiscard]] constexpr path_view filename() const noexcept
        {
            if (m_text.empty() || is_root())
                return {};
            return view_(detail::part_of(detail::last_name_begin(m_text), m_text.end()));
        }

        /// The filename without its extension: `a.tar` of `a.tar.gz`; the whole name if there is
        /// no extension (`.bashrc`, `..`). It is never made of dots only, unless it is the name.
        [[nodiscard]] constexpr path_view stem() const noexcept
        {
            const nd_string_view name = filename().m_text;
            return view_(detail::part_of(name.begin(), detail::extension_begin(name)));
        }

        /// The last `.` of the filename and what follows it, if there is a character that is not
        /// a dot before it (`.bashrc`, `..` and `..x` have none); empty if there is none. The
        /// extension of `a.` is `.`, so it differs from none.
        [[nodiscard]] constexpr path_view extension() const noexcept
        {
            const nd_string_view name = filename().m_text;
            return view_(detail::part_of(detail::extension_begin(name), name.end()));
        }

        /// The path without its root: what an absolute path has after the `/`, and a relative
        /// path as it is. Iterating it gives the names.
        [[nodiscard]] constexpr path_view relative_part() const noexcept
        {
            return view_(detail::part_of(
                m_text.begin() + (detail::is_absolute_text(m_text) ? 1 : 0), m_text.end()));
        }

        /// @return whether the elements of `prefix` are the first elements of this path: `a/b` is
        ///         a prefix of `a/b/c` and `a` is not a prefix of `ab`. The empty path is one of
        ///         every path, and a path is one of itself.
        [[nodiscard]] constexpr bool starts_with(path_view prefix) const noexcept;

        /// The elements that come after those of `prefix`.
        /// @pre starts_with(prefix) (critical)
        [[nodiscard]] constexpr path_view strip_prefix(path_view prefix) const noexcept;

        /// @return whether `ext` can be put as an extension by replace_extension: it is empty, or
        ///         starts with a `.` and has no `/` (the time is that of its length)
        [[nodiscard]] static constexpr bool is_extension(path_view ext) noexcept
        {
            return detail::is_extension_text(std::string_view(ext.m_text));
        }

        // --- makes a path ------------------------------------------------------------------

        /// The path without `.` and with `x/..` taken away: the shortest text of the same path.
        /// What is left of a relative path can start with `..`, which is normalized. A `..`
        /// above the root of an absolute path is dropped, as the system does: `/..` is `/`.
        [[nodiscard]] inline path normalize() const;

        /// The path of `rhs` below this one: the empty one is the other, else they are joined
        /// with a `/` (there is none after the root). The text is not touched, so `rhs` that
        /// starts with `..` can take a name of this path away, and the result is not
        /// normalized, which is as it is for a path that is not used to reach the file system:
        /// for that, see scope_to.
        /// The result is the pieces, to be converted to a path at once (the way of `+` of
        /// strings, see path_concator): `path p = a / b / c;` allocates once.
        /// @pre !rhs.is_absolute() (critical)
        [[nodiscard]] inline path_concator<path_view> operator/(path_view rhs) const;

        /// The path that, joined to `base`, makes this one: what is left of this path after the
        /// elements it has in common with `base`, with a `..` for each element that is left of
        /// `base`. The empty path if they are the same.
        /// @return nothing if there is a `..` left of `base`: the name it stands for is not known
        ///         (it can only be so for a relative `base`)
        /// @pre both are absolute, or both are relative (critical), and normalized (audit)
        [[nodiscard]] inline std::optional<path> relative_to(path_view base) const;

        /// This path with its prefix replaced: `with` joined to what comes after `prefix`.
        /// @pre starts_with(prefix), and what comes after it is relative (critical): it is, unless
        ///      `prefix` is empty and the path absolute
        [[nodiscard]] inline path replace_prefix(path_view prefix, path_view with) const;

        /// This path with its filename replaced by `name`, which is relative and can have
        /// several elements (the root has no filename: `name` comes below it).
        /// @pre !name.is_absolute() (critical)
        [[nodiscard]] inline path replace_filename(path_view name) const;

        /// This path with its extension replaced by `extension`, which is empty (to take the
        /// extension away), or starts with a `.` and has no `/` (is_extension).
        /// @pre the path has a filename (critical), and is_extension(extension)
        [[nodiscard]] inline path replace_extension(path_view extension) const;

        /// The join of this path, of the outside, below `base`, which cannot leave `base`: the
        /// one that is for a path that is going to reach the file system.
        /// @throws if !scopable() and ec is null; else the error is stored (the path is empty),
        ///         and ec is cleared on success
        [[nodiscard]] inline path scope_to(path_view base, error_code_ptr ec = nullptr) const;

    private:
        friend class path;
        friend class detail::path_iterator;

        constexpr explicit path_view(nd_string_view text) noexcept : m_text(text) {}
        static constexpr path_view view_(nd_string_view text) noexcept { return path_view(text); }

        nd_string_view m_text;
    };

    /// The paths are equal if their texts are, which is if their elements are.
    constexpr bool operator==(path_view lhs, path_view rhs) noexcept
    {
        return lhs.str() == rhs.str();
    }
} // namespace jio

// A path_view is cheap to copy, and its iterators outlive it: it is a view and a borrowed range.
template <> inline constexpr bool std::ranges::enable_view<jio::path_view> = true;
template <> inline constexpr bool std::ranges::enable_borrowed_range<jio::path_view> = true;

namespace jio
{
    namespace detail
    {
        /// The elements of a text: the root as one element of one character if the text starts
        /// with `/`, then what lies between the `/`, which can be empty. Nothing for the empty
        /// text. The end is the position after the last character.
        class path_iterator
        {
        public:
            using value_type = path_view;
            using reference = path_view;
            using pointer = void;
            using difference_type = std::ptrdiff_t;
            using iterator_category = std::input_iterator_tag;
            using iterator_concept = std::bidirectional_iterator_tag;

            constexpr path_iterator() noexcept = default;

            constexpr path_view operator*() const noexcept { return path_view(m_element); }

            constexpr path_iterator &operator++() noexcept
            {
                if (m_element.end() == m_text.end())
                    m_done = true;
                else
                    start_at_(m_element.begin() == m_text.begin() && absolute_()
                                  ? m_element.end()
                                  : m_element.end() + 1);
                return *this;
            }

            constexpr path_iterator operator++(int) noexcept
            {
                path_iterator before = *this;
                ++*this;
                return before;
            }

            constexpr path_iterator &operator--() noexcept
            {
                if (m_done) // from the end: the last element
                {
                    m_done = false;
                    if (m_text.size() == 1 && absolute_()) // the root
                        root_();
                    else
                        back_from_(m_text.end());
                }
                else if (m_element.begin() == names_()) // before the first name: the root
                {
                    root_();
                }
                else
                {
                    back_from_(m_element.begin() - 1); // the separator before
                }
                return *this;
            }

            constexpr path_iterator operator--(int) noexcept
            {
                path_iterator before = *this;
                --*this;
                return before;
            }

            friend constexpr bool operator==(const path_iterator &lhs,
                                             const path_iterator &rhs) noexcept
            {
                return lhs.m_done == rhs.m_done &&
                       (lhs.m_done || lhs.m_element.begin() == rhs.m_element.begin());
            }

        private:
            friend class jio::path_view;

            constexpr path_iterator(nd_string_view text, bool at_end) noexcept
                : m_text(text), m_done(at_end || text.empty())
            {
                if (m_done)
                    return;
                if (absolute_())
                    root_();
                else
                    start_at_(m_text.begin());
            }

            constexpr bool absolute_() const noexcept { return is_absolute_text(m_text); }
            constexpr text_iterator names_() const noexcept
            {
                return m_text.begin() + (absolute_() ? 1 : 0);
            }

            constexpr void root_() noexcept
            {
                m_element = part_of(m_text.begin(), m_text.begin() + 1);
            }

            // The element that starts at `begin` and ends before the next `/`.
            constexpr void start_at_(text_iterator begin) noexcept
            {
                m_element = part_of(begin, std::ranges::find(begin, m_text.end(), '/'));
            }

            // The element that ends at `end` and starts after the `/` before it.
            constexpr void back_from_(text_iterator end) noexcept
            {
                m_element = part_of(std::ranges::find(std::reverse_iterator(end),
                                                      std::reverse_iterator(names_()), '/')
                                        .base(),
                                    end);
            }

            nd_string_view m_text{};
            nd_string_view m_element{};
            bool m_done{true};
        };
    } // namespace detail

    constexpr path_view::iterator path_view::begin() const noexcept
    {
        return iterator(m_text, false);
    }
    constexpr path_view::iterator path_view::end() const noexcept
    {
        return iterator(m_text, true);
    }

    constexpr bool path_view::starts_with(path_view prefix) const noexcept
    {
        return std::ranges::mismatch(prefix, *this).in1 == prefix.end();
    }

    constexpr path_view path_view::strip_prefix(path_view prefix) const noexcept
    {
        JIO_Expects_critical(starts_with(prefix));
        const auto rest = std::ranges::mismatch(prefix, *this).in2;
        return view_(
            detail::part_of(rest == end() ? m_text.end() : (*rest).str().begin(), m_text.end()));
    }

    inline namespace literals
    {
        [[nodiscard]] JIO_CONSTEVAL_LITERAL path operator""_path(const char *text,
                                                                 std::size_t length) noexcept;
    }

    /// A path that owns its text. Whether it is normalized is kept. The functions that path_view
    /// has are here too, and forward to it.
    class path
    {
    public:
        using iterator = detail::path_iterator;
        using const_iterator = iterator;

        /// The empty path.
        constexpr path() noexcept = default;

        /// Checked: a text of the outside is a path if it is UTF-8 with no NUL, which nothing
        /// skips, and, after what the flags do with it, grammatical (no empty node). It is kept,
        /// and whether it is normalized is remembered. On an error the path is empty, and the
        /// text of the rvalue overload is not taken.
        /// @throws if ec is null and the text is not UTF-8 or has a NUL (illegal_byte_sequence), or
        ///         has an empty node without merge_separators
        explicit path(const string &text, path_flags flags = path_flags::standard,
                      error_code_ptr ec = nullptr)
            : path(from_text_(text, flags, ec))
        {
        }
        explicit path(string &&text, path_flags flags = path_flags::standard,
                      error_code_ptr ec = nullptr)
            : path(from_text_(std::move(text), flags, ec))
        {
        }

        /// A copy of the text of a view, which the view has by construction (whether it is
        /// normalized is worked out).
        path(path_view part) : m_text(part.str()), m_normalized(part.is_normalized()) {}

        path(const path &) = default;
        path(path &&other) noexcept
            : m_text(std::move(other.m_text)), m_normalized(std::exchange(other.m_normalized, true))
        {
        }
        path &operator=(const path &) = default;
        path &operator=(path &&other) noexcept
        {
            m_text = std::move(other.m_text);
            m_normalized = std::exchange(other.m_normalized, true);
            return *this;
        }

        // --- primitives -------------------------------------------------------------------
        nt_string_view str() const noexcept { return m_text; }
        bool empty() const noexcept { return m_text.empty(); }
        iterator begin() const noexcept { return path_view(*this).begin(); }
        iterator end() const noexcept { return path_view(*this).end(); }

        /// Whether the text is normalized, as it was worked out when the path was made.
        bool is_normalized() const noexcept { return m_normalized; }

        // --- the same as path_view's ------------------------------------------------------
        [[nodiscard]] bool is_absolute() const noexcept { return path_view(*this).is_absolute(); }
        [[nodiscard]] bool is_root() const noexcept { return path_view(*this).is_root(); }
        [[nodiscard]] bool scopable() const noexcept { return path_view(*this).scopable(); }
        [[nodiscard]] path_view parent() const noexcept { return path_view(*this).parent(); }
        [[nodiscard]] path_view filename() const noexcept { return path_view(*this).filename(); }
        [[nodiscard]] path_view stem() const noexcept { return path_view(*this).stem(); }
        [[nodiscard]] path_view extension() const noexcept { return path_view(*this).extension(); }
        [[nodiscard]] path_view relative_part() const noexcept
        {
            return path_view(*this).relative_part();
        }
        [[nodiscard]] bool starts_with(path_view prefix) const noexcept
        {
            return path_view(*this).starts_with(prefix);
        }
        [[nodiscard]] path_view strip_prefix(path_view prefix) const noexcept
        {
            return path_view(*this).strip_prefix(prefix);
        }
        [[nodiscard]] std::optional<path> relative_to(path_view base) const
        {
            return path_view(*this).relative_to(base);
        }
        [[nodiscard]] path replace_prefix(path_view prefix, path_view with) const
        {
            return path_view(*this).replace_prefix(prefix, with);
        }
        [[nodiscard]] path replace_filename(path_view name) const
        {
            return path_view(*this).replace_filename(name);
        }
        [[nodiscard]] path replace_extension(path_view extension) const
        {
            return path_view(*this).replace_extension(extension);
        }
        [[nodiscard]] path normalize() const
        {
            return m_normalized ? *this : path_view(*this).normalize();
        }
        [[nodiscard]] inline path_concator<path_view> operator/(path_view rhs) const;
        [[nodiscard]] path scope_to(path_view base, error_code_ptr ec = nullptr) const
        {
            return path_view(*this).scope_to(base, ec);
        }

        /// This path replaced by its join with `rhs`.
        /// @pre !rhs.is_absolute() (critical)
        inline path &operator/=(path_view rhs);

    private:
        friend class path_view;
        template <typename> friend class path_concator;
        friend JIO_CONSTEVAL_LITERAL path literals::operator""_path(const char *,
                                                                    std::size_t) noexcept;

        // The text and what is known of it, in the way of the library.
        path(string &&text, bool normalized) noexcept
            : m_text(std::move(text)), m_normalized(normalized)
        {
        }
        // A literal.
        constexpr path(borrow_t, nt_string_view text, bool normalized) noexcept
            : m_text(borrow, text), m_normalized(normalized)
        {
        }
        static path make_(string &&text, bool normalized) noexcept
        {
            return path(std::move(text), normalized);
        }
        static JIO_CONSTEVAL_LITERAL path literal_(nt_string_view text, bool normalized) noexcept
        {
            return path(borrow, text, normalized);
        }

        template <typename Text>
        static path from_text_(Text &&text, path_flags flags, error_code_ptr ec);

        string m_text;
        bool m_normalized{true};
    };

    inline path_view::path_view(const path &whole) noexcept : m_text(whole.str()) {}

    static_assert(std::bidirectional_iterator<detail::path_iterator>);
    static_assert(std::ranges::bidirectional_range<path_view> && std::ranges::view<path_view> &&
                  std::ranges::common_range<path_view> && std::ranges::borrowed_range<path_view>);
    static_assert(std::ranges::bidirectional_range<path> && std::ranges::common_range<path> &&
                  !std::ranges::borrowed_range<path>);
    static_assert(!std::is_constructible_v<path_view, std::string_view>);

    /// The order of the lists of elements, node by node, so that what is below a path comes
    /// right after it: `a`, `a/b`, then `a b` (which text order would put before `a/b`).
    constexpr std::strong_ordering operator<=>(path_view lhs, path_view rhs) noexcept
    {
        return std::lexicographical_compare_three_way(lhs.begin(), lhs.end(), rhs.begin(),
                                                      rhs.end(), [](path_view a, path_view b)
                                                      { return a.str() <=> b.str(); });
    }

    // --- implementation of what is not inline -----------------------------------------------

    namespace detail
    {
        /// What the pieces of a join have so far: when to put a `/` between them. The empty path
        /// is no piece, and nothing follows the root but the name.
        struct path_join_state
        {
            bool any = false;
            bool root_only = false;

            template <typename Visit> void add(path_view piece, const Visit &visit)
            {
                if (piece.empty())
                    return;
                if (any && !root_only)
                    visit(std::string_view("/"));
                visit(std::string_view(piece.str()));
                root_only = !any && piece.is_root();
                any = true;
            }
        };

        template <typename T> struct is_path_concator : std::false_type
        {
        };
        template <typename L> struct is_path_concator<path_concator<L>> : std::true_type
        {
        };
    } // namespace detail

    /// What `a / b` is: the pieces of a join, not a path. It converts to a path only as an
    /// rvalue, so `path p = a / b / c;` allocates once and copies each piece once (the way of the
    /// concator of strings), and `auto x = a / b; path p = x;` does not compile.
    /// A path_concator refers to the paths it joins: it must not outlive the full expression that
    /// made it, so never keep one in a variable.
    template <typename L> class path_concator
    {
    public:
        /// The path of the pieces.
        /// @throws if it would be longer than max_size(), or the allocation fails
        [[nodiscard]] path to_path() const
        {
            string text = detail::build_from_pieces<char, std::char_traits<char>>(
                default_resource(),
                [&](const auto &visit)
                {
                    detail::path_join_state state;
                    visit_pieces_(visit, state);
                });
            const bool normalized = detail::is_normalized_text(text);
            return path::make_(std::move(text), normalized);
        }

        operator path() const && { return to_path(); }

        /// The join with one more path.
        /// @pre !rhs.is_absolute() (critical)
        [[nodiscard]] path_concator<path_concator> operator/(path_view rhs) const
        {
            JIO_Expects_critical(!rhs.is_absolute());
            return path_concator<path_concator>(*this, rhs);
        }

    private:
        template <typename> friend class path_concator;
        friend class path_view;

        path_concator(const L &left, path_view right) : m_left(left), m_right(right) {}

        template <typename Visit>
        void visit_pieces_(const Visit &visit, detail::path_join_state &state) const
        {
            if constexpr (detail::is_path_concator<L>::value)
                m_left.visit_pieces_(visit, state);
            else
                state.add(m_left, visit);
            state.add(m_right, visit);
        }

        L m_left;
        path_view m_right;
    };

    inline path_concator<path_view> path::operator/(path_view rhs) const
    {
        return path_view(*this) / rhs;
    }

    inline path &path::operator/=(path_view rhs)
    {
        return *this = (*this / rhs).to_path();
    }

    template <typename Text> path path::from_text_(Text &&text, path_flags flags, error_code_ptr ec)
    {
        clear_error(ec);
        if (!detail::is_valid_text(text))
        {
            set_error_or_throw<invalid_path>(ec, std::errc::illegal_byte_sequence,
                                             "the text of a path is UTF-8 with no NUL");
            return path();
        }
        const bool merge = has_flag(flags, path_flags::merge_separators);
        const bool normalize = has_flag(flags, path_flags::normalize);
        const bool empty_node = detail::has_empty_node(text);
        if (empty_node && !merge)
        {
            set_error_or_throw<invalid_path>(ec, std::errc::invalid_argument,
                                             "a path has no empty node");
            return path();
        }
        if (!empty_node)
        {
            const bool normalized = detail::is_normalized_text(text);
            if (normalized || !normalize)
                return make_(string(std::forward<Text>(text)), normalized);
        }
        string processed = detail::processed_text(text, normalize);
        const bool normalized = normalize || detail::is_normalized_text(processed);
        return make_(std::move(processed), normalized);
    }

    inline path path_view::normalize() const
    {
        return path::make_(detail::processed_text(m_text, true), true);
    }

    inline path_concator<path_view> path_view::operator/(path_view rhs) const
    {
        JIO_Expects_critical(!rhs.is_absolute());
        return path_concator<path_view>(*this, rhs);
    }

    inline std::optional<path> path_view::relative_to(path_view base) const
    {
        JIO_Expects_critical(is_absolute() == base.is_absolute());
        JIO_Expects_audit(is_normalized() && base.is_normalized());
        const auto [mine, theirs] = std::ranges::mismatch(*this, base);
        std::size_t ups = 0;
        for (const path_view up : std::ranges::subrange(theirs, base.end()))
        {
            if (up.str() == ".."_nt)
                return std::nullopt;
            ++ups;
        }
        const bool rest = mine != end();
        string text = detail::build_from_pieces<char, std::char_traits<char>>(
            default_resource(),
            [&](const auto &visit)
            {
                for (std::size_t i = 0; i < ups; ++i)
                {
                    if (i != 0)
                        visit(std::string_view("/"));
                    visit(std::string_view(".."));
                }
                if (rest)
                {
                    if (ups != 0)
                        visit(std::string_view("/"));
                    visit(std::string_view(detail::part_of((*mine).str().begin(), m_text.end())));
                }
            });
        const bool normalized = detail::is_normalized_text(text);
        return path::make_(std::move(text), normalized);
    }

    inline path path_view::replace_prefix(path_view prefix, path_view with) const
    {
        const path_view rest = strip_prefix(prefix);
        return (with / rest).to_path();
    }

    inline path path_view::replace_filename(path_view name) const
    {
        return (parent() / name).to_path();
    }

    inline path path_view::replace_extension(path_view extension) const
    {
        const nd_string_view ext = extension.str();
        JIO_Expects_critical(!filename().empty());
        JIO_Expects(is_extension(extension));
        const path_view old = this->extension();
        string text = concat(detail::part_of(m_text.begin(), old.m_text.begin()), ext);
        const bool normalized = detail::is_normalized_text(text);
        return path::make_(std::move(text), normalized);
    }

    inline path path_view::scope_to(path_view base, error_code_ptr ec) const
    {
        clear_error(ec);
        if (!scopable())
        {
            set_error_or_throw<invalid_path>(ec, std::errc::invalid_argument,
                                             "the path is not below the one it is scoped to");
            return path();
        }
        return (base / *this).to_path();
    }

    inline namespace literals
    {
        /// `"a/b"_path`: a path of the literal, which has to be UTF-8 with no NUL and to have no
        /// empty node; the check is made at compile time, and the text is not copied.
        [[nodiscard]] JIO_CONSTEVAL_LITERAL path operator""_path(const char *text,
                                                                 std::size_t length) noexcept
        {
            const nd_string_view view(text, length, src_capacity(length + 1));
            if (!detail::is_valid_text(view) || detail::has_empty_node(view))
                detail::not_a_valid_path();
            return path::literal_(nt_string_view(text, length, src_capacity(length + 1)),
                                  detail::is_normalized_text(view));
        }
    } // namespace literals
} // namespace jio

// A path is hashed like its text.
template <> struct std::hash<jio::path_view>
{
    std::size_t operator()(jio::path_view p) const noexcept
    {
        return std::hash<std::string_view>{}(std::string_view(p.str()));
    }
};
template <> struct std::hash<jio::path>
{
    std::size_t operator()(const jio::path &p) const noexcept
    {
        return std::hash<std::string_view>{}(std::string_view(p.str()));
    }
};
