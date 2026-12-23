cmake_minimum_required(VERSION 3.20)
project(ssmod C CXX RC)

# 32-bit only: the game is x86. Configure from a vcvars32 prompt (see build.bat).
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded")
set(CMAKE_CXX_STANDARD 17)

set(SDL3_SRC "" CACHE PATH "SDL3 source tree (empty = download 3.4.2)")
if(NOT SDL3_SRC)
  include(FetchContent)
  FetchContent_Populate(sdl3 GIT_REPOSITORY https://github.com/libsdl-org/SDL.git GIT_TAG release-3.4.2 GIT_SHALLOW ON)
  set(SDL3_SRC ${sdl3_SOURCE_DIR})
endif()
set(SDL_STATIC ON CACHE BOOL "" FORCE)
set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
foreach(sub AUDIO VIDEO RENDER CAMERA GPU DIALOG TRAY)
  set(SDL_${sub} OFF CACHE BOOL "" FORCE)
endforeach()
add_subdirectory(${SDL3_SRC} sdl3 EXCLUDE_FROM_ALL)

# Target is not called "dinput8" so the import library does not clash with the system one
# (SDL links the system dinput8 import library by that name).
add_library(ssmod SHARED src/dllmain.cpp src/timing.cpp src/display.cpp src/input.cpp src/ui.cpp src/pad.cpp src/restore.cpp src/carry.cpp src/icons.rc src/dinput8.def)
target_include_directories(ssmod PRIVATE src) # icons.rc finds icons.bin through this
target_link_libraries(ssmod PRIVATE SDL3::SDL3-static d3d9 winmm)
set_target_properties(ssmod PROPERTIES OUTPUT_NAME dinput8 ARCHIVE_OUTPUT_NAME ssmod_implib)
target_compile_options(ssmod PRIVATE /W3 /O2 /GS-)
