# slang-effects (working name): passes and render state declared in Slang,
# cooked into packages. See docs/DESIGN.md.
#
# Targets:
#   sfx        package reader + JSON dump; no Slang dependency
#   sfx_cook   the cooker, over the Slang API
#   sfxc       command-line cooker
#   sfx_tests  doctest suite (SFX_BUILD_TESTS)
cmake_minimum_required(VERSION 3.24)
project(slang_effects LANGUAGES CXX)

option(SFX_BUILD_COOKER "Build the cooker and sfxc (needs the Slang SDK)" ON)
option(SFX_BUILD_TESTS "Build the tests" ON)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(MSVC)
    set(SFX_WARNINGS /W4 /permissive-)
else()
    set(SFX_WARNINGS -Wall -Wextra -Wpedantic -Wshadow)
endif()

# ---------------------------------------------------------------- runtime
add_library(sfx
    src/core/package.cpp
    src/core/package_builder.cpp
    src/core/json.cpp)
add_library(sfx::sfx ALIAS sfx)
target_include_directories(sfx PUBLIC include)
target_compile_options(sfx PRIVATE ${SFX_WARNINGS})

# ---------------------------------------------------------------- cooker
if(SFX_BUILD_COOKER)
    include(cmake/Slang.cmake)

    add_library(sfx_cook
        src/cook/cook.cpp
        src/cook/reflect.cpp
        src/cook/spirv_scan.cpp)
    add_library(sfx::cook ALIAS sfx_cook)
    target_include_directories(sfx_cook PUBLIC include PRIVATE src)
    target_link_libraries(sfx_cook PUBLIC sfx PRIVATE sfx::slang)
    target_compile_options(sfx_cook PRIVATE ${SFX_WARNINGS})
    # Where shaders find `import sfx;` by default. Callers can override.
    target_compile_definitions(sfx_cook PRIVATE
        SFX_DEFAULT_MODULE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/shaders")
    set_target_properties(sfx_cook PROPERTIES BUILD_RPATH "${SFX_SLANG_LIB_DIR}")

    add_executable(sfxc tools/sfxc.cpp)
    target_link_libraries(sfxc PRIVATE sfx_cook)
    target_compile_options(sfxc PRIVATE ${SFX_WARNINGS})
    set_target_properties(sfxc PROPERTIES BUILD_RPATH "${SFX_SLANG_LIB_DIR}")
endif()

# ---------------------------------------------------------------- tests
if(SFX_BUILD_TESTS AND SFX_BUILD_COOKER)
    include(FetchContent)
    FetchContent_Declare(doctest
        GIT_REPOSITORY https://github.com/doctest/doctest.git
        GIT_TAG        v2.5.3
        GIT_SHALLOW    TRUE
        SOURCE_SUBDIR  none)
    FetchContent_MakeAvailable(doctest)

    enable_testing()
    add_executable(sfx_tests
        tests/main.cpp
        tests/test_package.cpp
        tests/test_cook.cpp)
    target_include_directories(sfx_tests PRIVATE "${doctest_SOURCE_DIR}" src)
    target_link_libraries(sfx_tests PRIVATE sfx_cook)
    target_compile_options(sfx_tests PRIVATE ${SFX_WARNINGS})
    target_compile_definitions(sfx_tests PRIVATE
        SFX_TEST_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests")
    set_target_properties(sfx_tests PROPERTIES BUILD_RPATH "${SFX_SLANG_LIB_DIR}")
    add_test(NAME sfx_tests COMMAND sfx_tests)
endif()
