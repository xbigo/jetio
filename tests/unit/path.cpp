#include <jio/jio.hpp>
#include <jio/path_io.hpp>

#include <algorithm>
#include <format>
#include <ranges>
#include <set>
#include <sstream>
#include <string>
#include <unordered_set>
#include <vector>

#include <catch2/catch_test_macros.hpp>

using namespace jio;

namespace
{
    // The elements of a path as strings.
    std::vector<std::string> elements(path_view p)
    {
        std::vector<std::string> out;
        for (const path_view element : p)
            out.emplace_back(element.str());
        return out;
    }

    std::vector<std::string> reversed(path_view p)
    {
        std::vector<std::string> out;
        for (const path_view element : p | std::views::reverse)
            out.emplace_back(element.str());
        return out;
    }

    using strings = std::vector<std::string>;

    path make(std::string_view text, path_flags flags = path_flags::standard)
    {
        return path(string(text), flags);
    }
} // namespace

TEST_CASE("a path is a range of path_views", "[path]")
{
    static_assert(std::ranges::bidirectional_range<path> &&
                  std::ranges::bidirectional_range<path_view>);
    static_assert(std::is_same_v<std::ranges::range_value_t<path>, path_view>);
    static_assert(std::ranges::borrowed_range<path_view> && !std::ranges::borrowed_range<path>);
    static_assert(std::is_convertible_v<path, path_view>);
    static_assert(!std::is_convertible_v<std::string_view, path_view>);
}

TEST_CASE("the elements of a path: the root, then the names", "[path]")
{
    CHECK(elements(""_path).empty());
    CHECK(elements("/"_path) == strings{"/"});
    CHECK(elements("a"_path) == strings{"a"});
    CHECK(elements("a/b"_path) == strings{"a", "b"});
    CHECK(elements("/a"_path) == strings{"/", "a"});
    CHECK(elements("/a/b"_path) == strings{"/", "a", "b"});
    CHECK(elements(make("../a")) == strings{"..", "a"});
    CHECK(elements(make("a/./b", path_flags::none)) == strings{"a", ".", "b"});
}

TEST_CASE("walking back gives the same elements, reversed", "[path]")
{
    for (const char *text : {"", "/", "a", "a/b/c", "/a", "/a/b/c", "../x", "x/./y"})
    {
        const path p = make(text, path_flags::none);
        strings forward = elements(p);
        std::ranges::reverse(forward);
        CHECK(reversed(p) == forward);
    }
}

TEST_CASE("a path has no empty element", "[path]")
{
    // the text of the outside is merged, or it is refused
    for (const char *text : {"a//b", "a/", "//", "/a/", "/a//b", "a///"})
    {
        for (const std::string_view element : elements(make(text)))
            CHECK(!element.empty());
        error_code ec;
        const path refused(string(text), path_flags::normalize, &ec);
        CHECK(ec == std::errc::invalid_argument);
        CHECK(refused.empty());
        CHECK_THROWS_AS(path(string(text), path_flags::none), invalid_path);
    }
    CHECK(make("a//b").str() == "a/b"_nt);
    CHECK(make("a/b/").str() == "a/b"_nt);
    CHECK(make("//").str() == "/"_nt);
    CHECK(make("/a///b//").str() == "/a/b"_nt);
    CHECK(make("a//b", path_flags::merge_separators).str() == "a/b"_nt);
}

TEST_CASE("empty() is what the range says: no element", "[path]")
{
    CHECK(path().empty());
    CHECK(std::ranges::empty(path()));
    CHECK(!"/"_path.empty()); // the root has one element
    CHECK(std::ranges::distance("/"_path) == 1);
    CHECK(!std::ranges::empty("/"_path));
    CHECK("/"_path.is_root());
    CHECK(!"/a"_path.is_root());
    CHECK(!path().is_root());
}

TEST_CASE("absolute or relative", "[path]")
{
    CHECK("/"_path.is_absolute());
    CHECK("/a/b"_path.is_absolute());
    CHECK(!""_path.is_absolute());
    CHECK(!"a/b"_path.is_absolute());

    // the names only: drop the root
    std::vector<std::string> names;
    for (const path_view name : "/a/b"_path | std::views::drop("/a/b"_path.is_absolute()))
        names.emplace_back(name.str());
    CHECK(names == strings{"a", "b"});
}

TEST_CASE("normalized: no `.`, no `..` after a name, a relative path may start with `..`", "[path]")
{
    for (const char *text : {"", "/", "a", "a/b", "/a/b", "a.b/c.d", "a b/c", "...", "..", "../a",
                             "../../a/b", "/..a", "a/b..", ".hidden"})
        CHECK(make(text, path_flags::none).is_normalized());
    for (const char *text :
         {".", "./a", "a/.", "a/./b", "a/..", "a/../b", "/..", "/../a", "/a/..", "../a/../b"})
        CHECK(!make(text, path_flags::none).is_normalized());

    // a path worked it out when it was made; a view does it when asked
    const path p = make("a/../b", path_flags::none);
    CHECK(!p.is_normalized());
    CHECK(!path_view(p).is_normalized());
    CHECK(path_view(make("a/b")).is_normalized());
}

TEST_CASE("a path is made of valid UTF-8 with no NUL, whatever the flags", "[path]")
{
    const std::string_view bad_texts[] = {
        {"a\0b", 3},    // NUL
        "\xe2\x82",     // cut short
        "\xe1\x80\x20", // a continuation that is not
        "\xff",         // not a lead byte
        "a\xc0\x80z",   // an overlong NUL
        "a\xc0\xaf"
        "b",                // an overlong `/`
        "\xc1\xbf",         // the largest overlong of two bytes
        "\xe0\x9f\xbf",     // overlong of three bytes
        "\xf0\x8f\xbf\xbf", // overlong of four bytes
        "a\x80",            // a continuation byte alone
    };
    for (const std::string_view text : bad_texts)
        for (const path_flags flags : {path_flags::none, path_flags::standard})
        {
            error_code ec;
            const path bad(string(text), flags, &ec);
            CHECK(ec == std::errc::illegal_byte_sequence);
            CHECK(bad.empty());
            CHECK_THROWS_AS(path(string(text), flags), invalid_path);
        }

    error_code ec;
    const path good(string("dir/\xc3\xa9\xe2\x82\xac/\xf0\x9f\x98\x80"), path_flags::none, &ec);
    CHECK(!ec);
    CHECK(good.str() == "dir/\xc3\xa9\xe2\x82\xac/\xf0\x9f\x98\x80"_nt);

    // the edges of the ranges are valid
    for (const std::string_view text : std::initializer_list<std::string_view>{
             "\xc2\x80", "\xdf\xbf", "\xe0\xa0\x80", "\xed\x9f\xbf", "\xee\x80\x80",
             "\xf0\x90\x80\x80", "\xf4\x8f\xbf\xbf"})
        CHECK(path(string(text)).str() == string(text));
}

TEST_CASE("normalize makes the shortest text of the path", "[path]")
{
    CHECK(make("a/./b//c/", path_flags::none | path_flags::merge_separators).normalize().str() ==
          "a/b/c"_nt);
    CHECK(make("a/b/../c", path_flags::none).normalize().str() == "a/c"_nt);
    CHECK(make("/a/../b", path_flags::none).normalize().str() == "/b"_nt);
    CHECK(make("/a/b/..", path_flags::none).normalize().str() == "/a"_nt);
    CHECK(make("/a/..", path_flags::none).normalize().str() == "/"_nt);
    CHECK(make(".", path_flags::none).normalize().str() == ""_nt);
    CHECK(make("a/..", path_flags::none).normalize().str() == ""_nt);
    CHECK(make("a/./b", path_flags::none).normalize().is_normalized());

    // what is left of a relative path can start with `..`, which is normalized
    const path up = make("a/../../b", path_flags::none).normalize();
    CHECK(up.str() == "../b"_nt);
    CHECK(up.is_normalized());
}

TEST_CASE("paths are ordered by their elements, so what is below a path follows it", "[path]")
{
    // text order would put `a b`, `a-b` and `a.b` between `a` and `a/b`
    std::set<path> ordered;
    for (const char *text : {"a b", "a.b", "a/b/c", "a", "a/b", "a-b", "/a", "", "b", "a/c"})
        ordered.insert(make(text));
    std::vector<std::string> texts;
    for (const path &p : ordered)
        texts.emplace_back(std::string_view(p.str()));
    CHECK(texts == strings{"", "/a", "a", "a/b", "a/b/c", "a/c", "a b", "a-b", "a.b", "b"});

    CHECK("a"_path < "a/b"_path);
    CHECK("a/b"_path < "a b"_path);
    CHECK(path_view("a/b"_path) <=> path_view("a/b"_path) == std::strong_ordering::equal);
    CHECK(("/a"_path <=> "a"_path) == std::strong_ordering::less); // the root is an element, `/`
}

TEST_CASE("a prefix is made of whole elements", "[path]")
{
    CHECK("a/b/c"_path.starts_with("a/b"_path));
    CHECK("a/b/c"_path.starts_with("a"_path));
    CHECK("a/b/c"_path.starts_with("a/b/c"_path));
    CHECK("a/b/c"_path.starts_with(""_path));
    CHECK(path().starts_with(path()));
    CHECK(!"ab/c"_path.starts_with("a"_path)); // not the text
    CHECK(!"a"_path.starts_with("a/b"_path));
    CHECK("/a/b"_path.starts_with("/"_path));
    CHECK("/a/b"_path.starts_with("/a"_path));
    CHECK(!"/a"_path.starts_with("a"_path));
    CHECK(!"a"_path.starts_with("/"_path));

    CHECK("a/b/c"_path.strip_prefix("a"_path).str() == "b/c"_nt);
    CHECK("a/b/c"_path.strip_prefix("a/b"_path).str() == "c"_nt);
    CHECK("a/b/c"_path.strip_prefix("a/b/c"_path).empty());
    CHECK("a/b/c"_path.strip_prefix(""_path).str() == "a/b/c"_nt);
    CHECK("/a/b"_path.strip_prefix("/"_path).str() == "a/b"_nt);
    CHECK("/a"_path.strip_prefix("/a"_path).empty());
    CHECK("a/b"_path.strip_prefix("a"_path).str().is_terminated());
}

TEST_CASE("relative_to: the path that, joined to the base, makes this one", "[path]")
{
    const auto relative = [](const char *p, const char *base)
    { return std::string(std::string_view(make(p).relative_to(make(base))->str())); };
    CHECK(relative("a/b/c", "a") == "b/c");
    CHECK(relative("a/b", "a/b") == "");
    CHECK(relative("a", "a/b/c") == "../..");
    CHECK(relative("a/x", "a/b") == "../x");
    CHECK(relative("/a/b/x", "/a/c/d") == "../../b/x");
    CHECK(relative("/a", "/") == "a");
    CHECK(relative("/", "/a/b") == "../..");
    CHECK(relative("../a", "b") == "../../a");
    CHECK(relative("", "a") == "..");
    CHECK(relative("a", "") == "a");

    // a `..` left of the base is a name that is not known
    CHECK(!make("a").relative_to(make("../x")));
    CHECK(!make("a").relative_to(make("..")).has_value());
    CHECK(make("../a").relative_to(make("../b")).value().str() == "../a"_nt);

    // and it is the one: base / relative is this, when there is no `..` to take a name away
    const path base = make("/x/y");
    const path target = make("/x/z/w");
    CHECK(path(base / *target.relative_to(base)).normalize() == target);
}

TEST_CASE("a path_view becomes a path without a word, a path only by a copy", "[path]")
{
    static_assert(std::is_convertible_v<path_view, path> && std::is_convertible_v<path, path_view>);
    path name = make("dir/a.txt").filename(); // a copy of the part, made before the temporary goes
    CHECK(name.str() == "a.txt"_nt);
    CHECK(name.is_normalized());
    const path_view tail = "x/y"_path.relative_part();
    path copy = tail;
    CHECK(copy == tail);
}

TEST_CASE("replace_prefix replaces what is there", "[path]")
{
    CHECK("/mnt/data/x/y"_path.replace_prefix("/mnt/data"_path, "/srv"_path).str() ==
          "/srv/x/y"_nt);
    CHECK("a/b/c"_path.replace_prefix("a"_path, "z/w"_path).str() == "z/w/b/c"_nt);
    CHECK("a/b/c"_path.replace_prefix("a/b"_path, ""_path).str() == "c"_nt);
    CHECK("a/b"_path.replace_prefix("a/b"_path, "x"_path).str() == "x"_nt);
    CHECK("/a/b"_path.replace_prefix("/a"_path, "/"_path).str() == "/b"_nt);
    CHECK("a/b"_path.replace_prefix(""_path, "x"_path).str() == "x/a/b"_nt);
    CHECK("/a"_path.replace_prefix("/"_path, "/x"_path).str() == "/x/a"_nt);
    CHECK("a/b"_path.replace_prefix("a"_path, "../x"_path).str() == "../x/b"_nt);
}

TEST_CASE("replace_filename and replace_extension", "[path]")
{
    CHECK("dir/a.txt"_path.replace_filename("b.txt"_path).str() == "dir/b.txt"_nt);
    CHECK("a.txt"_path.replace_filename("b"_path).str() == "b"_nt);
    CHECK("/a"_path.replace_filename("b/c"_path).str() == "/b/c"_nt);
    CHECK("/"_path.replace_filename("a"_path).str() == "/a"_nt); // the root has no filename
    CHECK(path().replace_filename("a"_path).str() == "a"_nt);

    const auto ext = [](const char *p, const char *e)
    {
        return std::string(
            std::string_view(make(p, path_flags::none).replace_extension(make(e)).str()));
    };
    CHECK(ext("photo.png", ".jpg") == "photo.jpg");
    CHECK(ext("dir/a.tar", ".bak") == "dir/a.bak");
    CHECK(ext("dir/a.tar.gz", ".zip") == "dir/a.tar.zip");
    CHECK(ext("a", ".txt") == "a.txt");
    CHECK(ext("a.txt", "") == "a");
    CHECK(ext("a.", ".x") == "a.x");
    CHECK(ext(".bashrc", ".bak") == ".bashrc.bak"); // it has no extension
    CHECK(ext("a/b.c", ".d.e") == "a/b.d.e");
    CHECK(ext("a/..x", ".y") == "a/..x.y"); // it has no extension: a name that is no `.` or `..`
    CHECK(ext("..", "") == "..");
    CHECK(ext("a", "..") == "a..");
}

TEST_CASE("is_extension says what replace_extension takes", "[path]")
{
    CHECK(path_view::is_extension(""_path));
    CHECK(path_view::is_extension("."_path));
    CHECK(path_view::is_extension(".txt"_path));
    CHECK(path_view::is_extension(".tar.gz"_path));
    CHECK(path_view::is_extension(".a..b"_path));
    CHECK(path_view::is_extension(".."_path));
    CHECK(!path_view::is_extension("txt"_path)); // it has to start with the dot
    CHECK(!path_view::is_extension(".a/b"_path)); // and to stay one name
}

TEST_CASE("the root has no parent: a `..` above it is dropped", "[path]")
{
    CHECK(make("/a/../..", path_flags::none).normalize().str() == "/"_nt);
    CHECK(make("/..", path_flags::none).normalize().str() == "/"_nt);
    CHECK(make("/../a/../../b", path_flags::none).normalize().str() == "/b"_nt);
    CHECK(make("/..").str() == "/"_nt);       // the standard flags normalize
    CHECK(make("../..").str() == "../.."_nt); // a relative path keeps them

    // without normalize it is only a text, and it is not normalized
    CHECK(make("/..", path_flags::none).str() == "/.."_nt);
    CHECK(!make("/..", path_flags::none).is_normalized());
}

TEST_CASE("the flags of the checked construction", "[path]")
{
    // the standard ones: merge the separators and normalize
    CHECK(make("a/./b/").str() == "a/b"_nt);
    CHECK(make("a/b/../c//d/").str() == "a/c/d"_nt);
    CHECK(make("../a/b").str() == "../a/b"_nt); // normalized, as it is
    CHECK(make(".").str() == ""_nt);

    // without normalize the text is kept, and not normalized
    const path kept = make("a/./b", path_flags::none);
    CHECK(kept.str() == "a/./b"_nt);
    CHECK(!kept.is_normalized());
    const path merged = make("a//./b/", path_flags::merge_separators);
    CHECK(merged.str() == "a/./b"_nt);
    CHECK(!merged.is_normalized());

    // a text that is normalized is not touched, with any flags
    for (const path_flags flags : {path_flags::none, path_flags::standard})
        CHECK(make("a/b", flags).str() == "a/b"_nt);
}

TEST_CASE("the text of an rvalue is moved in, and left alone on an error", "[path]")
{
    string text("a/b/c");
    const path copied(text);
    CHECK(text == "a/b/c"_nt);
    const path moved(std::move(text));
    CHECK(moved.str() == "a/b/c"_nt);

    string bad("a\xffz");
    error_code ec;
    const path none(std::move(bad), path_flags::standard, &ec);
    CHECK(ec);
    CHECK(bad == "a\xffz"_nt);
}

TEST_CASE("a literal is checked", "[path]")
{
    const path p = "x/y"_path;
    CHECK(p.is_normalized());
    CHECK(!"a/../b"_path.is_normalized()); // grammatical is enough
    CHECK("../a"_path.is_normalized());
    CHECK(""_path.empty());
}

TEST_CASE("join puts a path below another", "[path]")
{
    CHECK(path("a"_path / "b"_path).str() == "a/b"_nt);
    CHECK(path("/a"_path / "b/c"_path).str() == "/a/b/c"_nt);
    CHECK(path("/"_path / "a"_path).str() == "/a"_nt); // no separator after the root
    CHECK(path(""_path / "a"_path).str() == "a"_nt);   // the empty path is the unit
    CHECK(path("a"_path / ""_path).str() == "a"_nt);
    CHECK(path(""_path / ""_path).empty());
    CHECK(path("/"_path / ""_path).str() == "/"_nt);

    CHECK(path("a"_path / "b"_path).is_normalized());
    // a `..` takes a name away, and the path is not normalized: it is for scope_to to refuse
    CHECK(path("/abs/path"_path / "../b"_path).str() == "/abs/path/../b"_nt);
    CHECK(!path("/abs/path"_path / "../b"_path).is_normalized());
    CHECK(path("../a"_path / "../b"_path).is_normalized() == false);
    CHECK(path(""_path / "../b"_path).is_normalized());
    CHECK(path(path_view("/a"_path) / path_view("b"_path)).str() == "/a/b"_nt);
}

TEST_CASE("a chain of joins is one path, made at once", "[path]")
{
    const path a = "a"_path;
    const path root = "/"_path;
    path p = a / "b"_path / "c/d"_path;
    CHECK(p.str() == "a/b/c/d"_nt);
    CHECK((root / ""_path / "x"_path / ""_path / "y"_path).to_path().str() == "/x/y"_nt);
    CHECK((""_path / ""_path / a).to_path().str() == "a"_nt);
    CHECK((root / "../x"_path / "y"_path).to_path().is_normalized() == false);
    static_assert(std::is_convertible_v<path_concator<path_view> &&, path>);
    static_assert(!std::is_convertible_v<const path_concator<path_view> &, path>);
}

TEST_CASE("scope_to places a path below another and cannot leave it", "[path]")
{
    CHECK("a/b"_path.scope_to("/base"_path).str() == "/base/a/b"_nt);
    CHECK(""_path.scope_to("/base"_path).str() == "/base"_nt);
    CHECK("a"_path.scope_to("/"_path).str() == "/a"_nt);
    CHECK("a"_path.scope_to("../x"_path).str() == "../x/a"_nt);
    CHECK("a/b"_path.scope_to("/base"_path).is_normalized());

    CHECK("a/b"_path.scopable());
    CHECK(""_path.scopable());
    CHECK("..a"_path.scopable()); // a name, not the parent
    CHECK(!"/etc"_path.scopable());
    CHECK(!".."_path.scopable());
    CHECK(!make("../b").scopable());
    CHECK(!make("../../b").scopable());
    CHECK(!make("a/../../b", path_flags::none).scopable()); // it is not normalized
    CHECK_THROWS_AS(make("../b").scope_to("/base"_path), invalid_path);
    CHECK_THROWS_AS("/etc"_path.scope_to("/base"_path), invalid_path);
    CHECK_THROWS_AS(make("..").scope_to("/base"_path), invalid_path);

    // with an error code: no throw, an empty path, and the code is cleared on success
    error_code ec;
    CHECK("/etc"_path.scope_to("/base"_path, &ec).empty());
    CHECK(ec == std::errc::invalid_argument);
    CHECK("a"_path.scope_to("/base"_path, &ec).str() == "/base/a"_nt);
    CHECK(!ec);
}

TEST_CASE("parent drops the last element, and the root and the empty path are their own", "[path]")
{
    CHECK("a/b"_path.parent().str() == "a"_nt);
    CHECK("/a/b"_path.parent().str() == "/a"_nt);
    CHECK("/a"_path.parent().str() == "/"_nt);
    CHECK("a"_path.parent().empty()); // the empty path: the current directory
    CHECK("/"_path.parent().str() == "/"_nt);
    CHECK(path().parent().empty());
    CHECK(path_view("/"_path).parent().is_root());
}

TEST_CASE("filename is the last element, unless it is the root", "[path]")
{
    CHECK("a/b"_path.filename().str() == "b"_nt);
    CHECK("/a"_path.filename().str() == "a"_nt);
    CHECK("a"_path.filename().str() == "a"_nt);
    CHECK("/"_path.filename().empty());
    CHECK(path().filename().empty());
}

TEST_CASE("stem and extension split the filename at its last dot", "[path]")
{
    const auto split = [](const char *text) -> std::pair<std::string, std::string>
    {
        const path p = make(text, path_flags::none);
        return {std::string(std::string_view(p.stem().str())),
                std::string(std::string_view(p.extension().str()))};
    };
    using pair = std::pair<std::string, std::string>;
    CHECK(split("a/b.txt") == pair{"b", ".txt"});
    CHECK(split("b.txt") == pair{"b", ".txt"});
    CHECK(split("/x/a.tar.gz") == pair{"a.tar", ".gz"});
    CHECK(split("a/b") == pair{"b", ""});
    CHECK(split("a/b.") == pair{"b", "."}); // the dot alone is an extension, not none
    CHECK(split(".bashrc") == pair{".bashrc", ""});
    CHECK(split("a/.bashrc.bak") == pair{".bashrc", ".bak"});
    CHECK(split("..") == pair{"..", ""});
    CHECK(split("a/..x") == pair{"..x", ""}); // what is before the dot is only dots
    CHECK(split("...x") == pair{"...x", ""});
    CHECK(split("...") == pair{"...", ""});
    CHECK(split("..x.y") == pair{"..x", ".y"});
    CHECK(split("a..") == pair{"a.", "."});
    CHECK(split("a/..") == pair{"..", ""});
    CHECK(split("") == pair{"", ""});
    CHECK(split("/") == pair{"", ""});
    CHECK(split("dir.d/file") == pair{"file", ""}); // the dot of a directory is not of the file
    CHECK(split("a/\xc3\xa9.\xe2\x82\xac") == pair{"\xc3\xa9", ".\xe2\x82\xac"});

    // they are views of the path, and the end of the extension is the end of the path
    CHECK("a/b.txt"_path.extension().str().is_terminated());
}

TEST_CASE("the operator / joins, and /= replaces the path by the join", "[path]")
{
    path p = "/a"_path;
    p /= "b"_path;
    p /= path();
    p /= "c/d"_path;
    CHECK(p.str() == "/a/b/c/d"_nt);
    CHECK(path(p / "e"_path).str() == "/a/b/c/d/e"_nt);
    CHECK(path(path_view(p) / path_view("e"_path)).str() == "/a/b/c/d/e"_nt);
}

TEST_CASE("relative_part is the path without its root", "[path]")
{
    CHECK("/a/b"_path.relative_part().str() == "a/b"_nt);
    CHECK("a/b"_path.relative_part().str() == "a/b"_nt);
    CHECK("/"_path.relative_part().empty());
    CHECK(path().relative_part().empty());
    CHECK(elements("/a/b"_path.relative_part()) == strings{"a", "b"});
}

TEST_CASE("paths are compared and hashed by their text", "[path]")
{
    CHECK("a/b"_path == make("a/b"));
    CHECK("a/b"_path != "a/c"_path);
    CHECK("a"_path < "b"_path);
    CHECK(path_view("a/b"_path) == "a/b"_path);

    std::unordered_set<path> set;
    set.insert("a/b"_path);
    CHECK(set.contains(make("a/b")));
    CHECK(std::hash<path>{}("a"_path) == std::hash<path_view>{}(path_view("a"_path)));
}

TEST_CASE("a path is written as its text, not as a list", "[path]")
{
    std::ostringstream os;
    os << "/a/b"_path << ' ' << path_view("c"_path);
    CHECK(os.str() == "/a/b c"_nt);
    CHECK(std::format("{} [{:>6}]", "/a/b"_path, path_view("x/y"_path)) == "/a/b [   x/y]");
}

TEST_CASE("a moved from path is the empty path", "[path]")
{
    path a = make("a/../b", path_flags::none);
    const path b = std::move(a);
    CHECK(!b.is_normalized());
    CHECK(a.empty()); // NOLINT(bugprone-use-after-move)
    CHECK(a.is_normalized());
}

TEST_CASE("only a normalized path becomes a native path", "[path]")
{
    CHECK(to_native("/a/b"_path).c_str() == std::string_view("/a/b"));
    CHECK(to_native("a/b"_path).size() == 3);
    error_code ec;
    CHECK(to_native(make("../a/b")).c_str() == std::string_view("../a/b")); // normalized
    CHECK(to_native(make("a/../b", path_flags::none), &ec).empty());
    CHECK(ec == std::errc::invalid_argument);
    CHECK_THROWS_AS(to_native(make("a/./b", path_flags::none)), invalid_path);
}
