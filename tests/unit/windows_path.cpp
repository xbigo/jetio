#include <jio/jio.hpp>
#include <jio/native_path.hpp>
#include <jio/windows_path.hpp>

#include <string>

#include <catch2/catch_test_macros.hpp>

using namespace jio;

namespace
{
    path make(std::string_view text, path_flags flags = path_flags::standard)
    {
        return path(string(text), flags);
    }

    // The text of a path for Windows, or "" if it is refused.
    std::u16string win(std::string_view text)
    {
        error_code ec;
        const auto wide = to_windows<char16_t>(make(text), &ec);
        return ec ? std::u16string(u"?") : std::u16string(std::u16string_view(wide));
    }

    // The text of the path of a text of Windows, or "?" if it is refused.
    std::string from(std::u16string_view text, path_flags flags = path_flags::standard)
    {
        error_code ec;
        const path p = from_windows(text, flags, &ec);
        return ec ? std::string("?") : std::string(std::string_view(p.str()));
    }
} // namespace

TEST_CASE("a path becomes the text of Windows", "[windows_path]")
{
    CHECK(win("/C:/x/y") == u"C:\\x\\y");
    CHECK(win("/c:/x") == u"c:\\x");
    CHECK(win("/C:") == u"C:\\"); // the root of the volume, not the directory of the drive
    CHECK(win("a/b") == u"a\\b");
    CHECK(win("../a") == u"..\\a");
    CHECK(win("") == u"");
    CHECK(win("/<unc>/server/share/x") == u"\\\\server\\share\\x");
    CHECK(win("/<unc>/server/share") == u"\\\\server\\share\\");
    CHECK(win("/C:/\xc3\xa9\xf0\x9f\x99\x82") == u"C:\\\u00e9\U0001F642");
}

TEST_CASE("a path that has no volume, or has an ambiguous name, is not converted", "[windows_path]")
{
    CHECK(win("/") == u"?");
    CHECK(win("/x") == u"?");
    CHECK(win("/<unc>") == u"?");
    CHECK(win("/<unc>/server") == u"?");
    CHECK(win("/1:/x") == u"?");
    CHECK(win("a\\b") == u"?");
    CHECK(win("a:b") == u"?");
    CHECK(win("C:") == u"?"); // relative: a name with a colon
    CHECK(win("/C:/a:stream") == u"?");
    CHECK(win("/C:/\xf8\x99\x99\x99\x89") == u"?"); // beyond U+10FFFF, which UTF-8 here reads
    CHECK(win("/C:/\xed\xa2\xa2") == u"?");         // a surrogate, which UTF-8 here reads
    CHECK(win("/<unc>/se:rver/share") == u"?");
    CHECK(win("/<unc>/?/share") == u"?"); // that is \\?\, the namespace of the devices

    for (const char *device : {"NUL", "nul", "Con", "PRN", "aux", "COM1", "lpt9", "COM\xc2\xb9",
                               "CONIN$", "conout$", "NUL.txt", "nul.tar.gz", "NUL  ", "COM1 .x"})
        CHECK(win(std::string("/C:/dir/") + device) == u"?");
    for (const char *name : {"COM0", "COM10", "LPT", "NULL", "CONIN", "xNUL", "NUL x", ".NUL"})
        CHECK(win(std::string("/C:/") + name) != u"?");
}

TEST_CASE("a text of Windows becomes a path", "[windows_path]")
{
    CHECK(from(u"C:\\x\\y") == "/C:/x/y");
    CHECK(from(u"C:/x/y") == "/C:/x/y");
    CHECK(from(u"C:\\") == "/C:");
    CHECK(from(u"c:\\") == "/c:");
    CHECK(from(u"a\\b") == "a/b");
    CHECK(from(u"..\\a") == "../a");
    CHECK(from(u"") == "");
    CHECK(from(u"\\\\server\\share\\x") == "/<unc>/server/share/x");
    CHECK(from(u"\\\\server\\share") == "/<unc>/server/share");
    CHECK(from(u"\\\\server\\share\\") == "/<unc>/server/share");
    CHECK(from(u"C:\\\u00e9\U0001F642") == "/C:/\xc3\xa9\xf0\x9f\x99\x82");

    // the flags work on the names below the volume, and `..` cannot leave it
    CHECK(from(u"C:\\a\\\\b\\.\\c\\") == "/C:/a/b/c");
    CHECK(from(u"C:\\..\\x") == "/C:/x");
    CHECK(from(u"C:\\a\\..\\..") == "/C:");
    CHECK(from(u"\\\\server\\share\\..\\x") == "/<unc>/server/share/x");
    CHECK(from(u"C:\\a\\..\\b", path_flags::merge_separators) == "/C:/a/../b");
    CHECK(from(u"C:\\a\\\\b", path_flags::none) == "?");
}

TEST_CASE("a text of Windows that is not a path of a volume is refused", "[windows_path]")
{
    CHECK(from(u"C:x") == "?");
    CHECK(from(u"C:") == "?");
    CHECK(from(u"\\x") == "?");
    CHECK(from(u"/x") == "?");
    CHECK(from(u"\\\\server") == "?");
    CHECK(from(u"\\\\server\\") == "?");
    CHECK(from(u"\\\\\\share") == "?");
    CHECK(from(u"\\\\?\\C:\\x") == "?");
    CHECK(from(u"\\\\.\\COM1") == "?");
    CHECK(from(u"a\\b:c") == "?");
    CHECK(from(u"C:\\x:stream") == "?");
    CHECK(from(u"\\\\se:rver\\share") == "?");
    CHECK(from(u"\\\\server\\.") == "?");
    CHECK(from(u"\\\\..\\share") == "?");
    CHECK(from(std::u16string_view(u"a\0b", 3)) == "?");
    CHECK(from(u"a\xd800"
               "b") == "?"); // a lone surrogate
    CHECK(from(u"a\xdc00") == "?");
}

TEST_CASE("what is converted comes back", "[windows_path]")
{
    for (const char *text :
         {"/C:/x/y", "/C:", "a/b", "../a/b", "/<unc>/s/sh", "/<unc>/s/sh/x/y", ""})
    {
        const path p = make(text);
        const auto wide = to_windows<char16_t>(p);
        CHECK(from_windows(std::u16string_view(wide)) == p);
    }
}

TEST_CASE("the exception form", "[windows_path]")
{
    CHECK_THROWS(to_windows<char16_t>(make("/x")));
    CHECK_THROWS(from_windows(std::u16string_view(u"C:x")));
}

TEST_CASE("the conversions of the platform", "[windows_path][native_path]")
{
#ifndef _WIN32
    CHECK(from_native("a//b/../c").str() == "a/c"_nt);
    CHECK(from_native("/a/./b/", path_flags::standard).str() == "/a/b"_nt);
    error_code ec;
    CHECK(from_native("a\xff", path_flags::standard, &ec).empty());
    CHECK(ec == std::errc::illegal_byte_sequence);
    CHECK(to_native("/a/b"_path).c_str() == std::string_view("/a/b"));
    ec = std::make_error_code(std::errc::io_error);
    (void)to_native("/a/b"_path, &ec);
    CHECK(!ec); // cleared
#else
    CHECK(from_native(L"C:\\a\\..\\b/c") == "/C:/b/c"_path);
    CHECK(std::wstring_view(to_native("/C:/a/b"_path)) == L"C:\\a\\b");
    error_code ec;
    CHECK(to_native("/a"_path, &ec).empty());
    CHECK(ec);
#endif
}
