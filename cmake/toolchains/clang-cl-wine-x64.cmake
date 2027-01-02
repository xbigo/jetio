# Windows x64 on Linux: the clang-cl and lld-link that come with MSVC, and the tests, run under
# Wine, in the image of tools/docker/msvc-wine.Dockerfile, which puts their wrappers on the PATH.
set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR AMD64)
set(CMAKE_C_COMPILER clang-cl)
set(CMAKE_CXX_COMPILER clang-cl)
set(CMAKE_LINKER lld-link)
set(CMAKE_AR llvm-lib)
set(CMAKE_RC_COMPILER rc)
set(CMAKE_MT mt)
set(CMAKE_CROSSCOMPILING_EMULATOR jetio-wine-run)
