# slang-effects: passes and render state declared in Slang,
# cooked into packages. See docs/DESIGN.md.
#
# Targets:
#   sfx        package reader + JSON dump; no Slang dependency
#   sfx_cook   the cooker, over the Slang API
#   sfxc       command-line cooker
#   sfx_reload a package that recooks when its source changes (SFX_BUILD_RELOAD)
#   sfx_vk     Vulkan objects for a package's passes (SFX_BUILD_VK)
#   sfx_mtl    Metal objects for a package's passes (SFX_BUILD_MTL, Apple only)
#   sfx_wgpu   WebGPU objects for a package's passes (SFX_BUILD_WGPU; Emscripten's
#              emdawnwebgpu port, or Dawn named by SFX_WGPU_TARGET)
#   sfx_tests  doctest suite (SFX_BUILD_TESTS)
#   sfx_render_tests  headless Vulkan tests (tests + cooker + sfx_vk)
#   sfx_mtl_tests     headless Metal tests (tests + cooker + sfx_mtl)
cmake_minimum_required(VERSION 3.24)
project(slang_effects VERSION 0.1.0 LANGUAGES CXX)

option(SFX_BUILD_COOKER "Build the cooker and sfxc (needs the Slang SDK)" ON)
option(SFX_BUILD_RELOAD "Build sfx_reload (with the cooker)" ON)
option(SFX_BUILD_TESTS "Build the tests" ON)
option(SFX_BUILD_VK "Build sfx_vk (needs the Vulkan headers and loader)" ON)
option(SFX_BUILD_MTL "Build sfx_mtl (Apple platforms)" ${APPLE})
option(SFX_BUILD_WGPU "Build sfx_wgpu (Emscripten, or Dawn via SFX_WGPU_TARGET)" OFF)
set(SFX_WGPU_TARGET "" CACHE STRING "Outside Emscripten: the CMake target providing webgpu/webgpu_cpp.h (Dawn)")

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
    src/core/json.cpp
    src/core/params.cpp
    src/core/wgsl.cpp)
add_library(sfx::sfx ALIAS sfx)
target_include_directories(sfx PUBLIC include)
# The public headers use C++20; projects that link any sfx target get it too.
target_compile_features(sfx PUBLIC cxx_std_20)
target_compile_options(sfx PRIVATE ${SFX_WARNINGS})

# ---------------------------------------------------------------- Vulkan
if(SFX_BUILD_VK)
    find_package(Vulkan REQUIRED)
    add_library(sfx_vk src/vk/vk.cpp)
    add_library(sfx::vk ALIAS sfx_vk)
    target_link_libraries(sfx_vk PUBLIC sfx Vulkan::Vulkan)
    # `VkFooInfo info{VK_STRUCTURE_TYPE_FOO}` is the usual Vulkan idiom.
    set(SFX_VK_WARNINGS ${SFX_WARNINGS})
    if(NOT MSVC)
        list(APPEND SFX_VK_WARNINGS -Wno-missing-field-initializers)
    endif()
    target_compile_options(sfx_vk PRIVATE ${SFX_VK_WARNINGS})
endif()

# ---------------------------------------------------------------- WebGPU
if(SFX_BUILD_WGPU)
    add_library(sfx_wgpu src/wgpu/wgpu.cpp)
    add_library(sfx::wgpu ALIAS sfx_wgpu)
    target_link_libraries(sfx_wgpu PUBLIC sfx)
    if(EMSCRIPTEN)
        target_compile_options(sfx_wgpu PUBLIC --use-port=emdawnwebgpu)
        target_link_options(sfx_wgpu PUBLIC --use-port=emdawnwebgpu)
    elseif(SFX_WGPU_TARGET)
        target_link_libraries(sfx_wgpu PUBLIC ${SFX_WGPU_TARGET})
    else()
        message(FATAL_ERROR "SFX_BUILD_WGPU outside Emscripten needs SFX_WGPU_TARGET (a Dawn target)")
    endif()
    target_compile_options(sfx_wgpu PRIVATE ${SFX_WARNINGS})
endif()

# ---------------------------------------------------------------- Metal
if(SFX_BUILD_MTL)
    enable_language(OBJCXX)
    add_library(sfx_mtl src/mtl/mtl.mm)
    add_library(sfx::mtl ALIAS sfx_mtl)
    target_link_libraries(sfx_mtl PUBLIC sfx "-framework Metal" "-framework Foundation")
    target_compile_options(sfx_mtl PRIVATE ${SFX_WARNINGS} -fobjc-arc)
endif()

# ---------------------------------------------------------------- cooker
if(SFX_BUILD_COOKER)
    include(cmake/Slang.cmake)

    add_library(sfx_cook
        src/cook/cook.cpp
        src/cook/reflect.cpp
        src/cook/spirv_scan.cpp
        src/cook/wgsl_scan.cpp)
    add_library(sfx::cook ALIAS sfx_cook)
    target_include_directories(sfx_cook PUBLIC include PRIVATE src)
    target_link_libraries(sfx_cook PUBLIC sfx PRIVATE sfx::slang)
    target_compile_options(sfx_cook PRIVATE ${SFX_WARNINGS})
    # Where shaders find `import sfx;` by default. Callers can override.
    target_compile_definitions(sfx_cook PRIVATE
        SFX_DEFAULT_MODULE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/shaders")
    set_target_properties(sfx_cook PROPERTIES BUILD_RPATH "${SFX_SLANG_LIB_DIR}")

    if(SFX_BUILD_RELOAD)
        find_package(Threads REQUIRED)
        add_library(sfx_reload src/reload/reload.cpp)
        add_library(sfx::reload ALIAS sfx_reload)
        target_link_libraries(sfx_reload PUBLIC sfx_cook Threads::Threads)
        target_compile_options(sfx_reload PRIVATE ${SFX_WARNINGS})
    endif()

    add_executable(sfxc tools/sfxc.cpp)
    target_link_libraries(sfxc PRIVATE sfx_cook)
    target_compile_options(sfxc PRIVATE ${SFX_WARNINGS})
    set_target_properties(sfxc PROPERTIES BUILD_RPATH "${SFX_SLANG_LIB_DIR}")
    sfx_copy_slang_runtime(sfxc)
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
    # MSVC 14.5x no longer accepts doctest's forward declaration of std::ostream.
    target_compile_definitions(sfx_tests PRIVATE DOCTEST_CONFIG_USE_STD_HEADERS)
    if(SFX_BUILD_RELOAD)
        target_sources(sfx_tests PRIVATE tests/test_reload.cpp)
        target_link_libraries(sfx_tests PRIVATE sfx_reload)  # brings sfx_cook
    else()
        target_link_libraries(sfx_tests PRIVATE sfx_cook)
    endif()
    target_compile_options(sfx_tests PRIVATE ${SFX_WARNINGS})
    target_compile_definitions(sfx_tests PRIVATE
        SFX_TEST_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests")
    set_target_properties(sfx_tests PROPERTIES BUILD_RPATH "${SFX_SLANG_LIB_DIR}")
    sfx_copy_slang_runtime(sfx_tests)
    add_test(NAME sfx_tests COMMAND sfx_tests)

    if(SFX_BUILD_VK OR SFX_BUILD_MTL)
        # Effects for the render tests, cooked with sfxc at build time.
        set(SFX_RENDER_PKG_DIR "${CMAKE_CURRENT_BINARY_DIR}/render")
        set(render_pkgs)
        foreach(name scene fill)
            set(src "${CMAKE_CURRENT_SOURCE_DIR}/tests/render/${name}.slang")
            set(out "${SFX_RENDER_PKG_DIR}/${name}.sfxpkg")
            add_custom_command(
                OUTPUT "${out}"
                COMMAND ${CMAKE_COMMAND} -E make_directory "${SFX_RENDER_PKG_DIR}"
                COMMAND sfxc "${src}" -o "${out}" --depfile "${out}.d"
                DEPENDS sfxc "${src}"
                DEPFILE "${out}.d"
                COMMENT "Cooking ${name}.slang"
                VERBATIM)
            list(APPEND render_pkgs "${out}")
        endforeach()
        add_custom_target(sfx_render_pkgs DEPENDS ${render_pkgs})
    endif()

    if(SFX_BUILD_VK)
        add_executable(sfx_render_tests tests/main.cpp tests/test_render.cpp)
        add_dependencies(sfx_render_tests sfx_render_pkgs)
        target_include_directories(sfx_render_tests PRIVATE "${doctest_SOURCE_DIR}")
        target_compile_definitions(sfx_render_tests PRIVATE DOCTEST_CONFIG_USE_STD_HEADERS)
        target_link_libraries(sfx_render_tests PRIVATE sfx_vk)
        target_compile_options(sfx_render_tests PRIVATE ${SFX_VK_WARNINGS})
        target_compile_definitions(sfx_render_tests PRIVATE
            SFX_RENDER_PKG_DIR="${SFX_RENDER_PKG_DIR}")
        add_test(NAME sfx_render_tests COMMAND sfx_render_tests
            WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")
        if(APPLE)
            # Homebrew's validation layer manifest names its library without
            # a path; let dlopen find it next to the loader.
            get_filename_component(vk_lib_dir "${Vulkan_LIBRARY}" DIRECTORY)
            set_tests_properties(sfx_render_tests PROPERTIES
                ENVIRONMENT "DYLD_FALLBACK_LIBRARY_PATH=${vk_lib_dir}:/usr/local/lib:/usr/lib")
        endif()
    endif()

    if(SFX_BUILD_MTL)
        add_executable(sfx_mtl_tests tests/main.cpp tests/test_render_mtl.mm)
        add_dependencies(sfx_mtl_tests sfx_render_pkgs)
        target_include_directories(sfx_mtl_tests PRIVATE "${doctest_SOURCE_DIR}" tests)
        target_compile_definitions(sfx_mtl_tests PRIVATE DOCTEST_CONFIG_USE_STD_HEADERS)
        target_link_libraries(sfx_mtl_tests PRIVATE sfx_mtl sfx_cook)
        target_compile_options(sfx_mtl_tests PRIVATE ${SFX_WARNINGS} -fobjc-arc)
        target_compile_definitions(sfx_mtl_tests PRIVATE
            SFX_RENDER_PKG_DIR="${SFX_RENDER_PKG_DIR}"
            SFX_TEST_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests")
        set_target_properties(sfx_mtl_tests PROPERTIES BUILD_RPATH "${SFX_SLANG_LIB_DIR}")
        # The debug layer turns API misuse into a failed run.
        add_test(NAME sfx_mtl_tests COMMAND sfx_mtl_tests
            WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")
        set_tests_properties(sfx_mtl_tests PROPERTIES
            ENVIRONMENT "MTL_DEBUG_LAYER=1;MTL_SHADER_VALIDATION=1")
    endif()
endif()
