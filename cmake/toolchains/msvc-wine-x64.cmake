# Windows x64 on Linux: MSVC and the tests run under Wine, in the image of
# tools/docker/msvc-wine.Dockerfile, which puts cl on the PATH.
set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR AMD64)
set(CMAKE_C_COMPILER cl)
set(CMAKE_CXX_COMPILER cl)
set(CMAKE_CROSSCOMPILING_EMULATOR jetio-wine-run)
