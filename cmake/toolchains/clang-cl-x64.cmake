# Windows x64 with the clang-cl that comes with MSVC, not another one of the PATH. Needs the
# environment of a developer prompt of Visual Studio, as the cl presets do.
if("$ENV{VCINSTALLDIR}" STREQUAL "")
    message(FATAL_ERROR "VCINSTALLDIR is not set; use a developer prompt of Visual Studio")
endif()
file(TO_CMAKE_PATH "$ENV{VCINSTALLDIR}" _vc)
string(REGEX REPLACE "/+$" "" _vc "${_vc}")
set(CMAKE_C_COMPILER "${_vc}/Tools/Llvm/x64/bin/clang-cl.exe")
set(CMAKE_CXX_COMPILER "${_vc}/Tools/Llvm/x64/bin/clang-cl.exe")
unset(_vc)
