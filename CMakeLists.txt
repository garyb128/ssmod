cmake_minimum_required(VERSION 3.20)
project(ssmod CXX)

# 32-bit only: the game is x86. Configure from a vcvars32 prompt (see build.bat).
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded")
set(CMAKE_CXX_STANDARD 17)

# Target is not called "dinput8" so the import library does not clash with the system one.
add_library(ssmod SHARED src/dllmain.cpp src/display.cpp src/timing.cpp src/input.cpp src/ui.cpp src/dinput8.def)
target_link_libraries(ssmod PRIVATE winmm)
set_target_properties(ssmod PROPERTIES OUTPUT_NAME dinput8 ARCHIVE_OUTPUT_NAME ssmod_implib)
target_compile_options(ssmod PRIVATE /W3 /O2 /GS-)
