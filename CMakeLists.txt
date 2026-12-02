cmake_minimum_required(VERSION 3.20)
project(Tilt VERSION 1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release)
endif()

# Link the C runtime statically everywhere (must be set before SDL3 is added so both agree).
if(MSVC)
  set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

# SDL3 is fetched and linked statically: the finished game is one self-contained executable.
include(FetchContent)
set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_STATIC ON CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
set(SDL_TESTS OFF CACHE BOOL "" FORCE)
set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
FetchContent_Declare(SDL3
  GIT_REPOSITORY https://github.com/libsdl-org/SDL.git
  GIT_TAG release-3.2.26
  GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(SDL3)

add_executable(tilt WIN32 MACOSX_BUNDLE src/main.cpp)
target_link_libraries(tilt PRIVATE SDL3::SDL3-static)
set_target_properties(tilt PROPERTIES
  OUTPUT_NAME "Tilt"
  MACOSX_BUNDLE_BUNDLE_NAME "Tilt"
  MACOSX_BUNDLE_GUI_IDENTIFIER "com.p1e2r.tilt"
  MACOSX_BUNDLE_BUNDLE_VERSION "1.0"
  MACOSX_BUNDLE_SHORT_VERSION_STRING "1.0")
if(MSVC)
  target_compile_options(tilt PRIVATE /W3 /utf-8)
else()
  target_compile_options(tilt PRIVATE -Wall -Wextra)
endif()

# Level solver test: proves every level can be beaten and prints its par.
enable_testing()
add_executable(tilt_solve tests/solve_test.cpp)
add_test(NAME levels_solvable COMMAND tilt_solve)
