#include <jio/jio.hpp>

#include <filesystem>
#include <set>
#include <vector>

#include <catch2/catch_test_macros.hpp>

using namespace jio;

TEST_CASE("a temporary file is a new file that is removed when it is closed", "[temp_file]")
{
    std::filesystem::path native;
    {
        auto [device, name] = temp_file("jio-test");
        native = std::filesystem::path(to_native(name));
        CHECK(std::filesystem::exists(native));
        CHECK(native.filename().string().starts_with("jio-test-"));
        CHECK(native.parent_path() == std::filesystem::temp_directory_path());

        std::vector<std::byte> data(10, std::byte{7});
        CHECK(jio::write(device, data).empty());
        jio::seek(device, 0);
        std::vector<std::byte> back(10);
        CHECK(read_full(device, back).size() == 10);
        CHECK(back == data);

        // the name can be opened by others while the file is open
        file_reader other(name);
        CHECK(other.size() == 10);
    }
    CHECK(!std::filesystem::exists(native));
}

TEST_CASE("the names of temporary files are not in use, and close removes the file", "[temp_file]")
{
    std::set<std::string> names;
    std::vector<std::pair<file_device, path>> files;
    for (int i = 0; i < 20; ++i)
    {
        files.push_back(temp_file());
        CHECK(names.insert(std::string(std::string_view(files.back().second.str()))).second);
    }
    const std::filesystem::path native(to_native(files[0].second));
    error_code ec;
    files[0].first.close(&ec);
    CHECK(!ec);
    CHECK(!std::filesystem::exists(native));
}

TEST_CASE("a temporary file in a directory that does not exist is the error of the open",
          "[temp_file]")
{
    const path missing = temp_directory() / "jio-no-such-directory"_path;
    const auto made = make_temp_file(missing);
    REQUIRE(!made);
    CHECK(made.error() == std::errc::no_such_file_or_directory);
    CHECK_THROWS_AS(temp_file(missing), io_error);
}
