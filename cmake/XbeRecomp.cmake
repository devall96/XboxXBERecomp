# Original Xbox static recompilation: xbe_recomp, the host runtime and add_xbe_image()
include_guard(GLOBAL)

get_filename_component(XBE_SDK_DIR ${CMAKE_CURRENT_LIST_DIR}/.. ABSOLUTE)
# build scripts find the SDK's xdk folder and THIRD_PARTY.txt through this
file(TO_NATIVE_PATH "${XBE_SDK_DIR}" XBE_SDK_DIR_NATIVE)
file(WRITE ${CMAKE_BINARY_DIR}/sdk_dir.txt "${XBE_SDK_DIR_NATIVE}\n")

include(FetchContent)
set(ZYDIS_BUILD_TOOLS OFF CACHE BOOL "" FORCE)
set(ZYDIS_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(ZYDIS_BUILD_DOXYGEN OFF CACHE BOOL "" FORCE)
FetchContent_Declare(zydis GIT_REPOSITORY https://github.com/zyantific/zydis.git GIT_TAG v4.1.1 GIT_SHALLOW TRUE)
FetchContent_Declare(tomlplusplus GIT_REPOSITORY https://github.com/marzer/tomlplusplus.git GIT_TAG v3.4.0 GIT_SHALLOW TRUE)
FetchContent_Declare(imgui GIT_REPOSITORY https://github.com/ocornut/imgui.git GIT_TAG v1.91.0 GIT_SHALLOW TRUE)
# SDL3 for controllers, static so it links into the exe
set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_STATIC ON CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
# Linux draws a game's own windows before the game's (a launcher) with SDL's renderer
if(WIN32)
    set(SDL_RENDER OFF CACHE BOOL "" FORCE)
else()
    set(SDL_RENDER ON CACHE BOOL "" FORCE)
endif()
set(SDL_GPU OFF CACHE BOOL "" FORCE)
set(SDL_CAMERA OFF CACHE BOOL "" FORCE)
# guest threads read the pads, which SDL's debug-only main thread checks reject
set(SDL_ASSERTIONS release CACHE STRING "" FORCE)
FetchContent_Declare(SDL3 GIT_REPOSITORY https://github.com/libsdl-org/SDL.git GIT_TAG release-3.4.16 GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(zydis tomlplusplus imgui SDL3)
set(XBE_SDL_INCLUDE ${sdl3_SOURCE_DIR}/include)
if(WIN32)
    set(XBE_SDL_LIB $<LINK_ONLY:SDL3::SDL3-static>)
else()
    # static as on Windows: SDL loads the desktop's Wayland, X11, PipeWire and PulseAudio itself, so a release runs on
    # what the player's system has. Building it needs their development packages (Wayland, xkbcommon, X11, PipeWire,
    # PulseAudio, ALSA, libdecor). The oldest glibc symbol versions for it too (core/glibc_compat.h).
    set(XBE_SDL_LIB SDL3::SDL3-static)
    if(NOT APPLE)
        target_compile_options(SDL3-static PRIVATE -include ${CMAKE_CURRENT_LIST_DIR}/../runtime/core/glibc_compat.h)
    endif()
endif()

# What the game needs to build its code on the player's PC (runtime/app/game_code.cpp), beside the executables: the
# recompiler, clang and lld from the toolchain building this, the game's configs, the XDK layouts they include and the
# headers the generated code includes
set(XBE_COMPILER_DIR ${CMAKE_BINARY_DIR}/compiler)
get_filename_component(XBE_LLVM_BIN ${CMAKE_CXX_COMPILER} DIRECTORY)
file(GLOB XBE_GAME_CONFIGS CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/config/*.toml)
set(XBE_COMPILER_HEADERS ${XBE_SDK_DIR}/runtime/cpu/x86_ops.h ${XBE_SDK_DIR}/runtime/cpu/x86_context.h)
file(GLOB XBE_FREESTANDING_HEADERS CONFIGURE_DEPENDS ${XBE_SDK_DIR}/runtime/cpu/freestanding/*)
file(GLOB XBE_LAYOUTS CONFIGURE_DEPENDS ${XBE_SDK_DIR}/xdk/*/layout.toml)
set(XBE_COPY_LAYOUTS)
foreach(layout ${XBE_LAYOUTS})
    get_filename_component(build_dir ${layout} DIRECTORY)
    get_filename_component(build ${build_dir} NAME)
    list(APPEND XBE_COPY_LAYOUTS COMMAND ${CMAKE_COMMAND} -E make_directory ${XBE_COMPILER_DIR}/xdk/${build}
         COMMAND ${CMAKE_COMMAND} -E copy_if_different ${layout} ${XBE_COMPILER_DIR}/xdk/${build})
endforeach()
# Linux: clang and ld.lld are the system's (game_code.cpp finds them), the package brings its own
if(WIN32)
    set(XBE_COPY_LLVM COMMAND ${CMAKE_COMMAND} -E copy_if_different ${XBE_LLVM_BIN}/clang.exe ${XBE_LLVM_BIN}/lld-link.exe
        ${XBE_SDK_DIR}/tools/LLVM-LICENSE.txt ${XBE_COMPILER_DIR})
elseif(APPLE)
    # macOS: a release brings its own clang and ld64.lld, built for the app's minimum macOS (a game's
    # tools/macos/build_llvm.sh); without one a development build uses the system's (game_code.cpp's Tool)
    set(XBE_MACOS_LLVM "" CACHE PATH "folder with the clang and ld64.lld a macOS release ships")
    if(XBE_MACOS_LLVM)
        set(XBE_COPY_LLVM COMMAND ${CMAKE_COMMAND} -E copy_if_different ${XBE_MACOS_LLVM}/clang
            ${XBE_MACOS_LLVM}/ld64.lld ${XBE_MACOS_LLVM}/LLVM-LICENSE.txt ${XBE_COMPILER_DIR})
    endif()
endif()
add_custom_target(compiler_files ALL
    COMMAND ${CMAKE_COMMAND} -E make_directory ${XBE_COMPILER_DIR}/config ${XBE_COMPILER_DIR}/include/cpu
            ${XBE_COMPILER_DIR}/include/freestanding
    ${XBE_COPY_LLVM}
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${XBE_GAME_CONFIGS} ${XBE_COMPILER_DIR}/config
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${XBE_COMPILER_HEADERS} ${XBE_COMPILER_DIR}/include/cpu
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${XBE_FREESTANDING_HEADERS} ${XBE_COMPILER_DIR}/include/freestanding
    ${XBE_COPY_LAYOUTS}
    VERBATIM)

# x86 to C++ recompiler
file(GLOB XBE_RECOMP_SOURCES CONFIGURE_DEPENDS ${XBE_SDK_DIR}/tools/recomp/*.cpp)
add_executable(xbe_recomp ${XBE_RECOMP_SOURCES})
set_target_properties(xbe_recomp PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${XBE_COMPILER_DIR})
target_include_directories(xbe_recomp PRIVATE ${XBE_SDK_DIR}/runtime ${XBE_SDK_DIR}/tools/recomp)
target_compile_definitions(xbe_recomp PRIVATE _CRT_SECURE_NO_WARNINGS)
target_link_libraries(xbe_recomp PRIVATE Zydis tomlplusplus::tomlplusplus)

# XDK signature scanner that writes a new title's config
add_executable(xbe_symbols ${XBE_SDK_DIR}/tools/symbols/main.cpp)
target_include_directories(xbe_symbols PRIVATE ${XBE_SDK_DIR}/runtime)
target_compile_definitions(xbe_symbols PRIVATE _CRT_SECURE_NO_WARNINGS)
target_link_libraries(xbe_symbols PRIVATE Zydis tomlplusplus::tomlplusplus)

set(XBE_IMGUI_SOURCES
    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp)
if(WIN32)
    list(APPEND XBE_IMGUI_SOURCES ${imgui_SOURCE_DIR}/backends/imgui_impl_dx12.cpp
                                  ${imgui_SOURCE_DIR}/backends/imgui_impl_win32.cpp)
else()
    # the SDL3 platform backend; SDL's renderer draws a game's own windows before the game's (a launcher)
    list(APPEND XBE_IMGUI_SOURCES ${imgui_SOURCE_DIR}/backends/imgui_impl_sdl3.cpp
                                  ${imgui_SOURCE_DIR}/backends/imgui_impl_sdlrenderer3.cpp)
    # this ImGui's SDL3 backends predate SDL 3.2's renames
    set_source_files_properties(${imgui_SOURCE_DIR}/backends/imgui_impl_sdl3.cpp
                                ${imgui_SOURCE_DIR}/backends/imgui_impl_sdlrenderer3.cpp
                                PROPERTIES COMPILE_DEFINITIONS SDL_ENABLE_OLD_NAMES)
endif()

file(GLOB XBE_RUNTIME_SOURCES CONFIGURE_DEPENDS ${XBE_SDK_DIR}/runtime/*/*.cpp)
# The renderers: Vulkan (gpu/vulkan.cpp) on Linux, D3D12 (gpu/d3d12.cpp) and Vulkan on Windows, picked by the renderer
# setting (gpu/backend_select.cpp). Vulkan comes through volk, so nothing links a Vulkan SDK; its headers, volk and VMA
# are fetched as sources, the HLSL to SPIR-V compiler is glslang with SPIRV-Tools (Linux: the system's, Windows: built
# from source here).
option(XBE_VULKAN "the Vulkan renderer (always on Linux, beside D3D12 on Windows)" ON)
# glslang built here rather than the system's: always on Windows; on Linux for releases built on an older system, whose
# own glslang is too old (the linux-portable preset)
option(XBE_FETCH_GLSLANG "build glslang and SPIRV-Tools from source" ${WIN32})
set(XBE_RENDERER_DEFS)
set(XBE_RENDERER_SOURCES)
set(XBE_RENDERER_LIBS)
set(XBE_RENDERER_INCLUDES)
if(NOT WIN32)
    set(XBE_VULKAN ON)
endif()
if(XBE_VULKAN)
    # SOURCE_SUBDIR none: their sources only, none of their CMake
    FetchContent_Declare(vulkan_headers GIT_REPOSITORY https://github.com/KhronosGroup/Vulkan-Headers.git
                         GIT_TAG v1.4.304 GIT_SHALLOW TRUE SOURCE_SUBDIR none)
    FetchContent_Declare(volk GIT_REPOSITORY https://github.com/zeux/volk.git GIT_TAG 1.4.304 GIT_SHALLOW TRUE
                         SOURCE_SUBDIR none)
    FetchContent_Declare(vma GIT_REPOSITORY https://github.com/GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator.git
                         GIT_TAG v3.2.0 GIT_SHALLOW TRUE SOURCE_SUBDIR none)
    FetchContent_MakeAvailable(vulkan_headers volk vma)
    if(WIN32 OR XBE_FETCH_GLSLANG)
        # one Vulkan SDK release of all three
        set(XBE_SPIRV_TAG vulkan-sdk-1.4.304.0)
        FetchContent_Declare(spirv_headers GIT_REPOSITORY https://github.com/KhronosGroup/SPIRV-Headers.git
                             GIT_TAG ${XBE_SPIRV_TAG} GIT_SHALLOW TRUE)
        FetchContent_Declare(spirv_tools GIT_REPOSITORY https://github.com/KhronosGroup/SPIRV-Tools.git
                             GIT_TAG ${XBE_SPIRV_TAG} GIT_SHALLOW TRUE)
        FetchContent_Declare(glslang GIT_REPOSITORY https://github.com/KhronosGroup/glslang.git
                             GIT_TAG ${XBE_SPIRV_TAG} GIT_SHALLOW TRUE)
        set(SPIRV_SKIP_TESTS ON CACHE BOOL "" FORCE)
        set(SPIRV_SKIP_EXECUTABLES ON CACHE BOOL "" FORCE)
        set(SPIRV_WERROR OFF CACHE BOOL "" FORCE)
        set(SPIRV_HEADERS_SKIP_EXAMPLES ON CACHE BOOL "" FORCE)
        set(SPIRV_HEADERS_SKIP_INSTALL ON CACHE BOOL "" FORCE)
        set(SKIP_SPIRV_TOOLS_INSTALL ON CACHE BOOL "" FORCE)
        set(ENABLE_OPT ON CACHE BOOL "" FORCE)
        set(ALLOW_EXTERNAL_SPIRV_TOOLS ON CACHE BOOL "" FORCE)
        set(ENABLE_HLSL ON CACHE BOOL "" FORCE)
        set(ENABLE_GLSLANG_BINARIES OFF CACHE BOOL "" FORCE)
        set(ENABLE_SPVREMAPPER OFF CACHE BOOL "" FORCE)
        set(GLSLANG_TESTS OFF CACHE BOOL "" FORCE)
        set(GLSLANG_ENABLE_INSTALL OFF CACHE BOOL "" FORCE)
        FetchContent_MakeAvailable(spirv_headers)
        set(SPIRV-Headers_SOURCE_DIR ${spirv_headers_SOURCE_DIR})
        FetchContent_MakeAvailable(spirv_tools glslang)
        list(APPEND XBE_RENDERER_LIBS glslang glslang-default-resource-limits SPIRV)
    else()
        find_package(glslang CONFIG REQUIRED)
        # link only: the package's include directory is /usr/include, which as -isystem breaks libstdc++'s header order
        list(APPEND XBE_RENDERER_LIBS $<LINK_ONLY:glslang::glslang> $<LINK_ONLY:glslang::SPIRV>
             $<LINK_ONLY:glslang::glslang-default-resource-limits>)
    endif()
    if(WIN32)
        list(APPEND XBE_RENDERER_DEFS VK_USE_PLATFORM_WIN32_KHR)
    endif()
    list(APPEND XBE_RENDERER_DEFS XBE_VULKAN IMGUI_IMPL_VULKAN_USE_VOLK)
    list(APPEND XBE_RENDERER_SOURCES ${volk_SOURCE_DIR}/volk.c ${imgui_SOURCE_DIR}/backends/imgui_impl_vulkan.cpp)
    list(APPEND XBE_RENDERER_INCLUDES ${vulkan_headers_SOURCE_DIR}/include ${volk_SOURCE_DIR} ${vma_SOURCE_DIR}/include)
    set_source_files_properties(${XBE_SDK_DIR}/runtime/gpu/spirv.cpp PROPERTIES COMPILE_DEFINITIONS ENABLE_HLSL)
    if(NOT WIN32)
        list(FILTER XBE_RUNTIME_SOURCES EXCLUDE REGEX "/gpu/d3d12\.cpp$")
    endif()
else()
    list(FILTER XBE_RUNTIME_SOURCES EXCLUDE REGEX "/gpu/(vulkan|spirv)\.cpp$")
endif()
# SDL's headers go to the input code alone (it is linked LINK_ONLY)
set_source_files_properties(${XBE_SDK_DIR}/runtime/core/input.cpp PROPERTIES INCLUDE_DIRECTORIES "${XBE_SDL_INCLUDE}")

# the executable of an image: the runtime, the game's host sources and hooks, compiled against GEN's headers
function(xbe_image_executable target GEN XBE_HASH GAME_SOURCES)
    add_executable(${target} WIN32 ${XBE_RUNTIME_SOURCES} ${XBE_HOST_SOURCES} ${GAME_SOURCES} ${XBE_IMGUI_SOURCES} ${XBE_HASH})
    add_dependencies(${target} compiler_files)
    # the import library of what the executable exports to its DLL goes to the compiler folder
    set_target_properties(${target} PROPERTIES ENABLE_EXPORTS ON ARCHIVE_OUTPUT_DIRECTORY ${XBE_COMPILER_DIR})
    target_include_directories(${target} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src ${XBE_SDK_DIR}/runtime ${GEN})
    target_include_directories(${target} SYSTEM PRIVATE ${imgui_SOURCE_DIR})
    target_compile_options(${target} PRIVATE -fno-strict-aliasing)
    target_compile_definitions(${target} PRIVATE ${XBE_RENDERER_DEFS})
    target_sources(${target} PRIVATE ${XBE_RENDERER_SOURCES})
    target_include_directories(${target} SYSTEM PRIVATE ${XBE_RENDERER_INCLUDES})
    target_link_libraries(${target} PRIVATE ${XBE_RENDERER_LIBS})
    target_link_libraries(${target} PRIVATE tomlplusplus::tomlplusplus ${XBE_SDL_LIB})
    if(WIN32)
        target_compile_definitions(${target} PRIVATE UNICODE _UNICODE _CRT_SECURE_NO_WARNINGS)
        target_link_libraries(${target} PRIVATE d3d12 dxgi dxguid d3dcompiler xaudio2 ole32 windowscodecs dbghelp winmm dwmapi ws2_32)
        target_link_libraries(${target} PRIVATE ${GEN}/code.lib delayimp)
        target_link_options(${target} PRIVATE -fuse-ld=lld -g -Wl,/delayload:${target}.dll)
    elseif(APPLE)
        # macOS: Apple's ld. Mach-O exports the executable's symbols to bundles it loads (-bundle_loader); no lazy
        # binding, no glibc symbol versions. The frameworks SDL's static library needs come with SDL3::SDL3-static.
        target_link_libraries(${target} PRIVATE pthread)
        set_target_properties(${target} PROPERTIES BUILD_RPATH "@executable_path" INSTALL_RPATH "@executable_path")
    else()
        # -rdynamic (ENABLE_EXPORTS) gives the library the runtime and the overrides; lazy binding is what lets the
        # executable start before the library exists
        target_link_libraries(${target} PRIVATE ${CMAKE_DL_LIBS} pthread)
        target_link_options(${target} PRIVATE -fuse-ld=lld -Wl,-z,lazy)
        # the oldest glibc symbol versions where a newer glibc added its own (core/glibc_compat.h)
        target_compile_options(${target} PRIVATE -include ${XBE_SDK_DIR}/runtime/core/glibc_compat.h)
        set_target_properties(${target} PROPERTIES BUILD_RPATH "$ORIGIN" INSTALL_RPATH "$ORIGIN")
    endif()
endfunction()

# XBE_FROM_METADATA: the executable from metadata/<game_dir> (see add_xbe_image), with no game code library
function(add_xbe_image_from_metadata target xbe game_dir)
    set(META ${CMAKE_CURRENT_SOURCE_DIR}/metadata/${game_dir})
    set(GEN ${CMAKE_CURRENT_BINARY_DIR}/metadata/${game_dir})
    foreach(file image_symbols.h x86_recomp_shared.h hook_exports.h imports.def xbe.sha1)
        if(NOT EXISTS ${META}/${file})
            message(FATAL_ERROR "XBE_FROM_METADATA: ${META}/${file} is missing. tools/metadata/make_metadata.py writes it.")
        endif()
        configure_file(${META}/${file} ${GEN}/${file} COPYONLY)
    endforeach()
    file(STRINGS ${META}/xbe.sha1 xbe_sha1 LIMIT_COUNT 1 REGEX "^[0-9a-f]+$")
    string(LENGTH "${xbe_sha1}" sha_length)
    if(NOT sha_length EQUAL 40)
        message(FATAL_ERROR "XBE_FROM_METADATA: ${META}/xbe.sha1 holds no SHA-1")
    endif()
    message(STATUS "${target}: built from ${META}, no game files (xbe SHA-1 ${xbe_sha1})")
    set(XBE_HASH ${CMAKE_CURRENT_BINARY_DIR}/${target}_xbe.cpp)
    file(CONFIGURE OUTPUT ${XBE_HASH} CONTENT "extern const char kImageSha1[] = \"${xbe_sha1}\";\n")
    # Windows: the import library the executable delay loads its DLL through, from the import list
    if(WIN32)
        add_custom_command(
            OUTPUT ${GEN}/code.lib
            COMMAND ${XBE_LLVM_BIN}/lld-link.exe /lib /machine:x64 /def:${GEN}/imports.def /out:${GEN}/code.lib
            DEPENDS ${GEN}/imports.def
            VERBATIM)
        add_custom_target(import_lib_${target} DEPENDS ${GEN}/code.lib)
    endif()
    file(GLOB GAME_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/${game_dir}/*.cpp)
    xbe_image_executable(${target} ${GEN} ${XBE_HASH} "${GAME_SOURCES}")
    if(WIN32)
        add_dependencies(${target} import_lib_${target})
    endif()
endfunction()

# One executable per recompiled image: the SDK runtime, XBE_HOST_SOURCES shared by every image of the game, and
# src/<game_dir> hooks only this image has. The image's code goes to <target>.dll beside it, which the executable delay
# loads: built here from config/<config> (partitions as that config sets them, library = "<target>.dll"), while a
# release leaves it out and the executable builds it from the player's xbe (runtime/app/game_code.cpp, which compiles
# with the same flags). Expects assets/<xbe> and the config's out = "generated/<game_dir>". At run time the game may be
# a disc image instead.
#
# XBE_FROM_METADATA builds the executable without the game (a release on a machine with no copy of it, such as CI):
# from metadata/<game_dir>/, the files xbe_recomp writes that the executable compiles against (image_symbols.h,
# x86_recomp_shared.h, hook_exports.h and imports.def: addresses, names, hooks and imports, no code or data of the
# game) and xbe.sha1, the xbe's SHA-1. tools/metadata/make_metadata.py writes the folder once from a copy of the game
# and check_metadata.py checks it holds nothing else. The image's code library is left out, as a release leaves it out.
option(XBE_FROM_METADATA "build the executable from metadata/<game_dir> instead of the game's xbe" OFF)
function(add_xbe_image target xbe config partitions game_dir)
    if(XBE_FROM_METADATA)
        add_xbe_image_from_metadata(${target} ${xbe} ${game_dir})
        return()
    endif()
    set(GEN ${CMAKE_CURRENT_SOURCE_DIR}/generated/${game_dir})
    set(GEN_SOURCES ${GEN}/x86_func_mapping.cpp)
    math(EXPR last "${partitions} - 1")
    foreach(i RANGE ${last})
        list(APPEND GEN_SOURCES ${GEN}/x86_recomp.${i}.cpp)
    endforeach()
    file(GLOB configs CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/config/*.toml ${XBE_SDK_DIR}/xdk/*/*.toml)
    # Windows: the executable delay loads the DLL through an import library. Linux needs none: the executable's weak
    # references to recompiled bodies bind lazily, at their first call, to the library loaded with RTLD_GLOBAL.
    set(import_lib)
    if(WIN32)
        set(import_lib COMMAND ${XBE_LLVM_BIN}/lld-link.exe /lib /machine:x64 /def:${GEN}/imports.def /out:${GEN}/code.lib)
    endif()
    add_custom_command(
        OUTPUT ${GEN}/codegen.stamp
        BYPRODUCTS ${GEN_SOURCES} ${GEN}/x86_recomp_shared.h ${GEN}/image_symbols.h ${GEN}/hook_exports.h
                   ${GEN}/exports.def ${GEN}/imports.def ${GEN}/code.lib
        COMMAND xbe_recomp config/${config} --xdk ${XBE_SDK_DIR}/xdk
        ${import_lib}
        COMMAND ${CMAKE_COMMAND} -E touch ${GEN}/codegen.stamp
        DEPENDS xbe_recomp ${configs} ${CMAKE_CURRENT_SOURCE_DIR}/assets/${xbe}
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
        COMMENT "Recompiling ${xbe}"
        VERBATIM)
    add_custom_target(recompile_${target} DEPENDS ${GEN}/codegen.stamp)
    file(GLOB GAME_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/${game_dir}/*.cpp)
    # the xbe's SHA-1: the executable checks the game it finds is the release it was made from
    set(xbe_file ${CMAKE_CURRENT_SOURCE_DIR}/assets/${xbe})
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${xbe_file})
    file(SHA1 ${xbe_file} xbe_sha1)
    set(XBE_HASH ${CMAKE_CURRENT_BINARY_DIR}/${target}_xbe.cpp)
    file(CONFIGURE OUTPUT ${XBE_HASH} CONTENT "extern const char kImageSha1[] = \"${xbe_sha1}\";\n")
    xbe_image_executable(${target} ${GEN} ${XBE_HASH} "${GAME_SOURCES}")
    add_dependencies(${target} recompile_${target})

    # without a C runtime: the executable passes on what the code calls
    add_library(${target}_code SHARED ${GEN_SOURCES})
    set_target_properties(${target}_code PROPERTIES OUTPUT_NAME ${target} CXX_EXTENSIONS OFF)
    set_source_files_properties(${GEN_SOURCES} PROPERTIES GENERATED TRUE)
    add_dependencies(${target}_code recompile_${target})
    target_include_directories(${target}_code PRIVATE ${XBE_SDK_DIR}/runtime ${GEN})
    target_include_directories(${target}_code SYSTEM PRIVATE ${XBE_SDK_DIR}/runtime/cpu/freestanding)
    target_compile_definitions(${target}_code PRIVATE X86_GAME_CODE)
    if(WIN32)
        target_compile_options(${target}_code PRIVATE -fms-compatibility-version=19.40 -O2 -fno-strict-aliasing -nostdinc
            -nostdinc++ -w)
        target_link_libraries(${target}_code PRIVATE ${target})
        target_link_options(${target}_code PRIVATE -fuse-ld=lld -Wl,/noentry,/nodefaultlib,/opt:noicf
            -Wl,/def:${GEN}/exports.def)
    elseif(APPLE)
        # lib<target>.dylib, linked as app/game_code.cpp links it on the player's Mac: what it calls of the executable
        # (the runtime, overrides) and the C++ library binds when it is loaded; the other names of aliases.txt are
        # linker aliases of their bodies, from the executable's exports (macos_alias_list.cmake)
        target_compile_options(${target}_code PRIVATE -O2 -fPIC -fno-strict-aliasing -nostdinc -nostdinc++ -w)
        add_custom_command(
            OUTPUT ${GEN}/alias_list.txt
            COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:${target}> -DALIASES=${GEN}/aliases.txt
                    -DOUT=${GEN}/alias_list.txt -P ${XBE_SDK_DIR}/cmake/macos_alias_list.cmake
            DEPENDS ${target} ${GEN}/codegen.stamp ${XBE_SDK_DIR}/cmake/macos_alias_list.cmake
            VERBATIM)
        add_custom_target(${target}_alias_list DEPENDS ${GEN}/alias_list.txt)
        add_dependencies(${target}_code ${target}_alias_list)
        set_property(TARGET ${target}_code APPEND PROPERTY LINK_DEPENDS ${GEN}/alias_list.txt)
        # (Apple's ld wants libSystem in every dylib: the same C library the executable has)
        target_link_options(${target}_code PRIVATE -nostdlib -lSystem -Wl,-undefined,dynamic_lookup
            "SHELL:-Wl,-alias_list,\"${GEN}/alias_list.txt\"")
    else()
        # lib<target>.so; what it calls of the runtime and the C library resolves against the executable at load time.
        # No -Bsymbolic: a recompiled function the executable overrides must bind to the override.
        target_compile_options(${target}_code PRIVATE -O2 -fPIC -fno-strict-aliasing -nostdinc -nostdinc++ -w)
        target_link_options(${target}_code PRIVATE -fuse-ld=lld -nostdlib -Wl,-z,undefs -Wl,--icf=none)
    endif()
    # a stamp from an earlier build on the executable's first start would outrank this DLL
    add_custom_command(TARGET ${target}_code POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E rm -f ${XBE_COMPILER_DIR}/work/${target}/built.txt)
endfunction()
