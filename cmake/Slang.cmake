# Finds the Slang SDK (headers + libslang-compiler), or fetches the pinned
# prebuilt release for the host. Defines the imported target sfx::slang and
# SFX_SLANG_LIB_DIR (for rpaths and test environments).
#
# Use an existing SDK with -DSLANG_ROOT=<dir containing include/slang.h>.

include(FetchContent)

set(SLANG_VERSION "2026.17" CACHE STRING "Slang release to fetch when SLANG_ROOT is not set")
set(SLANG_ROOT "$ENV{SLANG_ROOT}" CACHE PATH "Slang SDK root (include/slang.h, lib/)")

if(NOT SLANG_ROOT OR NOT EXISTS "${SLANG_ROOT}/include/slang.h")
    if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Darwin")
        set(_sfx_platform "macos")
    elseif(CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux")
        set(_sfx_platform "linux")
    elseif(CMAKE_HOST_WIN32)
        set(_sfx_platform "windows")
    endif()
    if(CMAKE_HOST_SYSTEM_PROCESSOR MATCHES "^(arm64|aarch64|ARM64)$")
        set(_sfx_arch "aarch64")
    elseif(CMAKE_HOST_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64)$")
        set(_sfx_arch "x86_64")
    endif()
    if(NOT _sfx_platform OR NOT _sfx_arch)
        message(FATAL_ERROR "No prebuilt Slang for ${CMAKE_HOST_SYSTEM_NAME}/${CMAKE_HOST_SYSTEM_PROCESSOR}; set SLANG_ROOT.")
    endif()
    set(_sfx_ext "tar.gz")
    if(_sfx_platform STREQUAL "windows")
        set(_sfx_ext "zip")
    endif()
    set(_sfx_asset "slang-${SLANG_VERSION}-${_sfx_platform}-${_sfx_arch}.${_sfx_ext}")
    # Known digest for the pinned release; other hosts download unverified.
    set(_sfx_sha_macos_aarch64 "9c374eccbf268768d68c1374e3519771c4d4a0992a2680e901bee72d5f000dd5")
    set(_sfx_sha "${_sfx_sha_${_sfx_platform}_${_sfx_arch}}")
    set(_sfx_url "https://github.com/shader-slang/slang/releases/download/v${SLANG_VERSION}/${_sfx_asset}")
    message(STATUS "SLANG_ROOT not set - fetching ${_sfx_asset}")
    if(_sfx_sha AND SLANG_VERSION STREQUAL "2026.17")
        FetchContent_Declare(slang_sdk URL "${_sfx_url}" URL_HASH "SHA256=${_sfx_sha}")
    else()
        message(WARNING "No pinned SHA256 for ${_sfx_asset}; downloading unverified.")
        FetchContent_Declare(slang_sdk URL "${_sfx_url}")
    endif()
    FetchContent_MakeAvailable(slang_sdk)
    set(SLANG_ROOT "${slang_sdk_SOURCE_DIR}" CACHE PATH "Slang SDK root" FORCE)
endif()

find_library(SFX_SLANG_LIBRARY
    NAMES slang-compiler slang
    PATHS "${SLANG_ROOT}/lib"
    NO_DEFAULT_PATH
    REQUIRED)
get_filename_component(SFX_SLANG_LIB_DIR "${SFX_SLANG_LIBRARY}" DIRECTORY)

add_library(sfx::slang SHARED IMPORTED GLOBAL)
set_target_properties(sfx::slang PROPERTIES
    IMPORTED_LOCATION "${SFX_SLANG_LIBRARY}"
    INTERFACE_INCLUDE_DIRECTORIES "${SLANG_ROOT}/include")
if(WIN32)
    # On Windows the import library is in lib/ and the DLL in bin/.
    set_target_properties(sfx::slang PROPERTIES
        IMPORTED_IMPLIB "${SFX_SLANG_LIBRARY}"
        IMPORTED_LOCATION "${SLANG_ROOT}/bin/slang-compiler.dll")
endif()

message(STATUS "Using Slang SDK: ${SLANG_ROOT}")

# sfx_copy_slang_runtime(<target>): on Windows, copies the Slang SDK's DLLs
# and its standard module next to <target> after each build. Windows looks
# next to the executable before PATH, so it loads this Slang and not another
# one found first (a Vulkan SDK on PATH has its own). Elsewhere the rpath
# does the same, and this does nothing. Projects that link sfx::cook or
# sfx::reload into an executable call it for that executable too.
function(sfx_copy_slang_runtime target)
    if(NOT WIN32)
        return()
    endif()
    file(GLOB dlls "${SLANG_ROOT}/bin/*.dll")
    file(GLOB modules LIST_DIRECTORIES true
        "${SLANG_ROOT}/bin/slang-standard-module-*" "${SLANG_ROOT}/lib/slang-standard-module-*")
    if(NOT dlls)
        message(WARNING "No DLLs in ${SLANG_ROOT}/bin: ${target} will load whichever Slang Windows finds")
        return()
    endif()
    add_custom_command(TARGET ${target} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different ${dlls} "$<TARGET_FILE_DIR:${target}>"
        VERBATIM)
    foreach(module IN LISTS modules)
        if(IS_DIRECTORY "${module}")
            get_filename_component(name "${module}" NAME)
            add_custom_command(TARGET ${target} POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E copy_directory "${module}" "$<TARGET_FILE_DIR:${target}>/${name}"
                VERBATIM)
        endif()
    endforeach()
endfunction()
