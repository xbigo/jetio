// Operations of path that make a path: the text is worked on and a string made.
#include <jio/jio.hpp>

#include <benchmark/benchmark.h>

namespace
{
    // Not normalized, and with empty nodes: short enough to be kept inside a string, and long.
    constexpr std::string_view short_text = "a//./b/../c/";
    constexpr std::string_view long_text =
        "/usr/local//share/./documents/projects/../projects/jetio/./docs//design/../design/path/";

    jio::path make_path(std::string_view text)
    {
        return jio::path(jio::string(text), jio::path_flags::none | jio::path_flags::merge_separators);
    }
} // namespace

static void path_construct_standard(benchmark::State &state)
{
    const jio::string text(state.range(0) == 0 ? short_text : long_text);
    for (auto _ : state)
        benchmark::DoNotOptimize(jio::path(text));
}
BENCHMARK(path_construct_standard)->Arg(0)->Arg(1);

static void path_normalize(benchmark::State &state)
{
    const jio::path p = make_path(state.range(0) == 0 ? short_text : long_text);
    for (auto _ : state)
        benchmark::DoNotOptimize(jio::path_view(p).normalize());
}
BENCHMARK(path_normalize)->Arg(0)->Arg(1);

static void path_relative_to(benchmark::State &state)
{
    const jio::path p = state.range(0) == 0
                            ? jio::path(jio::string("a/b/c"))
                            : jio::path(jio::string("/usr/local/share/documents/projects/jetio/docs"));
    const jio::path base = state.range(0) == 0
                               ? jio::path(jio::string("a/x/y"))
                               : jio::path(jio::string("/usr/local/lib/python/site-packages/numpy"));
    for (auto _ : state)
        benchmark::DoNotOptimize(p.relative_to(base));
}
BENCHMARK(path_relative_to)->Arg(0)->Arg(1);
