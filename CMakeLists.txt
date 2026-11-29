
cmake_minimum_required(VERSION 3.23)

enable_testing()

project(medit)

add_subdirectory(lib)


option(MEDIT_WARNINGS_AS_ERRORS "Fail the build on compiler warnings" OFF)
option(MEDIT_CLANG_TIDY "Run clang-tidy (.clang-tidy) on medit's sources while building" OFF)

# Warnings for medit's own code, through medit_common (not for lib/).
add_library(medit_warnings INTERFACE)
if (CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(
        medit_warnings
        INTERFACE
        -Wall
        -Wextra
        -Wpedantic
        -Wnon-virtual-dtor
        -Woverloaded-virtual
        -Wimplicit-fallthrough
        -Wformat=2
        -Wcast-align
        -Wextra-semi
        -Wold-style-cast
        -Winit-self
        -Wunreachable-code
        -Wno-unused-parameter
        -Wno-variadic-macros
        # Designated initializers leave out members with defaults on purpose.
        -Wno-missing-field-initializers
        )
    if (CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        # GCC's finds real ones too, but also many in inlined std code.
        target_compile_options(medit_warnings INTERFACE -Wnull-dereference)
    endif()
    if (CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        target_compile_options(
            medit_warnings
            INTERFACE
            -Wsuggest-override
            -Wduplicated-cond
            -Wduplicated-branches
            -Wlogical-op
            )
    endif()
    if (MEDIT_WARNINGS_AS_ERRORS)
        target_compile_options(medit_warnings INTERFACE -Werror)
    endif()
endif()

if (MEDIT_CLANG_TIDY)
    find_program(CLANG_TIDY_EXE NAMES clang-tidy REQUIRED)
    # Set before the targets in src/ and test/ are made; lib/ is added
    # without it. Headers only from this repository's src/ and include/.
    set(CMAKE_CXX_CLANG_TIDY
        ${CLANG_TIDY_EXE}
        "--header-filter=^${CMAKE_SOURCE_DIR}/(src|include)/")
endif()

add_library(
    medit_common
    INTERFACE
    )

add_subdirectory(src)

target_include_directories(
    medit_common
    INTERFACE
    include/
    ${CMAKE_SOURCE_DIR}/src/
    ./
    src/plugin/include
    src/plugin
    src/plugin/clang/include
    )

target_link_libraries(
    medit_common
    INTERFACE
    json
    ${CMAKE_THREAD_LIBS_INIT}
    nlohmann_json::nlohmann_json
    medit_warnings
    )

target_compile_features(
    medit_common
    INTERFACE
    cxx_std_20
    )

# PCRE2 for regular expressions in search; without it std::regex is used
# (slower, e.g. in the Emscripten build).
find_package(PkgConfig QUIET)
if (PkgConfig_FOUND AND NOT EMSCRIPTEN)
    pkg_check_modules(PCRE2 QUIET IMPORTED_TARGET libpcre2-8)
endif()
if (PCRE2_FOUND)
    message(STATUS "Search uses PCRE2 ${PCRE2_VERSION}")
    target_link_libraries(medit_common INTERFACE PkgConfig::PCRE2)
    target_compile_definitions(medit_common INTERFACE MEDIT_HAS_PCRE2)
else()
    message(STATUS "PCRE2 not found: search uses std::regex")
endif()

add_subdirectory(test)

# === medit ===================================================

add_executable(
    medit
    src/main.cpp
    src/registerdefaultplugins.cpp
    )

target_link_libraries(
    medit
    PRIVATE
    lib_medit
    medit_common
    medit_plugins
    )

file(
    COPY
    README.md
    DESTINATION
    ${CMAKE_BINARY_DIR}
    )

# Copied when configuring; configure again when they change, so that the
# build directory does not keep an old palette.
set_property(
    DIRECTORY
    APPEND
    PROPERTY CMAKE_CONFIGURE_DEPENDS
    data/oblivion.json
    data/oblivion-bg-black.json
    )

file(
    COPY
    data/oblivion.json
    data/oblivion-bg-black.json
    data/UbuntuMono-Regular.ttf
    data/Source_Code_Pro
    data/example_playback_scripts
    DESTINATION
    ${CMAKE_BINARY_DIR}/data
    )

if (EMSCRIPTEN)
    file(
        COPY
        index.html
        DESTINATION
        .
        )

    SET(CMAKE_CXX_FLAGS  "${CMAKE_CXX_FLAGS} -gsource-map ")
    SET(CMAKE_EXE_LINKER_FLAGS  "${CMAKE_EXE_LINKER_FLAGS} --source-map-base http://localhost:8000/")
endif()

# === code playback ===================================================

add_executable(
    code_playback
    src/codeplayback/codeplayback.cpp
    )

target_link_libraries(
    code_playback
    PRIVATE
    medit_common
    lib_medit
    medit_plugins ## Should not be required.. Well well
    sdlpp
    SDL2_image
    )

