
cmake_minimum_required(VERSION 3.23)

enable_testing()

# The version: see docs/version-design.md. Raise minor for a breaking
# change, step for any other release.
project(medit VERSION 0.1.0)

if (EMSCRIPTEN)
    # medit throws and catches: emscripten leaves exceptions out unless
    # asked, for everything (lib/ too).
    set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -fexceptions")
    set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} -fexceptions")
endif()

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
        # Only about Microsoft's ABI (class/struct in a declaration).
        target_compile_options(medit_warnings INTERFACE -Wno-mismatched-tags)
        if (EMSCRIPTEN)
            # EM_ASM's JavaScript refers to its arguments as $0, $1...
            target_compile_options(
                medit_warnings INTERFACE -Wno-dollar-in-identifier-extension)
        endif()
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

if (NOT EMSCRIPTEN)
    add_subdirectory(test)
endif()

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
    data/JetBrainsMono
    data/UbuntuMono-Regular.ttf
    data/Source_Code_Pro
    data/DejaVu
    data/example_playback_scripts
    DESTINATION
    ${CMAKE_BINARY_DIR}/data
    )

if (EMSCRIPTEN)
    # A page of its own (web/shell.html around the canvas): medit.html,
    # medit.js, medit.wasm and medit.data (the font and the palette, in
    # emscripten's file system under /data).
    set_target_properties(medit PROPERTIES SUFFIX ".html")
    target_link_options(
        medit
        PRIVATE
        -sUSE_SDL=2
        -sUSE_SDL_TTF=2
        -lembind # emscripten::val, for the canvas screen
        -sALLOW_MEMORY_GROWTH=1
        -sSTACK_SIZE=1048576
        --shell-file ${CMAKE_SOURCE_DIR}/web/shell.html
        # JetBrains Mono (SIL OFL 1.1, its licence in data/JetBrainsMono)
        "SHELL:--preload-file ${CMAKE_SOURCE_DIR}/data/JetBrainsMono/JetBrainsMono-Regular.ttf@/data/JetBrainsMono-Regular.ttf"
        # For characters Ubuntu Mono lacks (box drawing, arrows, Greek...).
        "SHELL:--preload-file ${CMAKE_SOURCE_DIR}/data/DejaVu/DejaVuSansMono.ttf@/data/DejaVuSansMono.ttf"
        "SHELL:--preload-file ${CMAKE_SOURCE_DIR}/data/oblivion.json@/data/oblivion.json"
        # A project to try it on (web/shell.html opens welcome.md); medit's
        # own source comes in medit-source.data, below.
        "SHELL:--preload-file ${CMAKE_SOURCE_DIR}/web/demo@/demo"
        )
    # medit's source under /demo/medit, a package of its own that the page
    # loads only when it is not embedded (web/shell.html).
    file(GLOB_RECURSE MEDIT_WEB_SOURCE CONFIGURE_DEPENDS
        ${CMAKE_SOURCE_DIR}/src/*
        ${CMAKE_SOURCE_DIR}/docs/*)
    add_custom_command(
        OUTPUT ${CMAKE_BINARY_DIR}/medit-source.data
               ${CMAKE_BINARY_DIR}/medit-source.js
        COMMAND ${EMSCRIPTEN_ROOT_PATH}/tools/file_packager
                ${CMAKE_BINARY_DIR}/medit-source.data
                --preload src@/demo/medit/src docs@/demo/medit/docs
                          README.md@/demo/medit/README.md
                          CMakeLists.txt@/demo/medit/CMakeLists.txt
                --exclude "*.ttf" "*.png" "*.bmp"
                --js-output=${CMAKE_BINARY_DIR}/medit-source.js --no-node
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
        DEPENDS ${MEDIT_WEB_SOURCE} ${CMAKE_SOURCE_DIR}/README.md
        COMMENT "Packing medit's source for the browser")
    add_custom_target(
        medit_web_source
        DEPENDS ${CMAKE_BINARY_DIR}/medit-source.data
                ${CMAKE_BINARY_DIR}/medit-source.js)
    add_dependencies(medit medit_web_source)
    set_property(
        TARGET medit
        APPEND
        PROPERTY LINK_DEPENDS ${CMAKE_SOURCE_DIR}/web/shell.html
                 ${CMAKE_SOURCE_DIR}/web/demo/welcome.md)
endif()

if (EMSCRIPTEN)
    # The thin client for medit --host web (docs/web-server-design.md): only
    # a screen, without the editor. In client/ as the page the server serves
    # (--web-root build/emscripten/client): index.html, .js and .wasm.
    add_executable(
        medit-client
        src/webclient/webclient.cpp
        src/screen/canvasscreen.cpp
        src/screen/browserkeys.cpp
        )
    target_link_libraries(
        medit-client
        PRIVATE
        medit_remote_screen
        medit_core
        medit_common
        )
    set_target_properties(
        medit-client
        PROPERTIES
        SUFFIX ".html"
        OUTPUT_NAME "index"
        RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/client)
    target_link_options(
        medit-client
        PRIVATE
        -lembind
        -lwebsocket.js
        -sALLOW_MEMORY_GROWTH=1
        --shell-file ${CMAKE_SOURCE_DIR}/web/client.html
        )
    set_property(
        TARGET medit-client
        APPEND
        PROPERTY LINK_DEPENDS ${CMAKE_SOURCE_DIR}/web/client.html)
    # Its font, next to it (web/fonts: JetBrains Mono and its licence)
    add_custom_command(
        TARGET medit-client
        POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory
                ${CMAKE_SOURCE_DIR}/web/fonts ${CMAKE_BINARY_DIR}/client/fonts)
endif()

if (EMSCRIPTEN)
    # medit on any page (docs/embed-design.md): a module that makes editors
    # on the page's canvases. Into embed/ with its script, example page and
    # font: medit-embed.js, index.html, medit-embed-core.js and .wasm.
    add_executable(
        medit-embed
        src/embed/embed.cpp
        src/registerdefaultplugins.cpp
        )
    target_link_libraries(
        medit-embed
        PRIVATE
        lib_medit
        medit_common
        medit_plugins
        )
    set_target_properties(
        medit-embed
        PROPERTIES
        OUTPUT_NAME "medit-embed-core"
        RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/embed)
    target_link_options(
        medit-embed
        PRIVATE
        -sUSE_SDL=2
        -sUSE_SDL_TTF=2
        -lembind
        -sMODULARIZE=1
        -sEXPORT_NAME=createMeditModule
        # The palette, in the module itself (no .data file to fetch)
        "SHELL:--embed-file ${CMAKE_SOURCE_DIR}/data/oblivion.json@/data/oblivion.json"
        -sENVIRONMENT=web
        -sALLOW_MEMORY_GROWTH=1
        -sSTACK_SIZE=1048576
        )
    add_custom_command(
        TARGET medit-embed
        POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy
                ${CMAKE_SOURCE_DIR}/web/embed/medit-embed.js
                ${CMAKE_SOURCE_DIR}/web/embed/index.html
                ${CMAKE_BINARY_DIR}/embed/
        COMMAND ${CMAKE_COMMAND} -E copy_directory
                ${CMAKE_SOURCE_DIR}/web/fonts ${CMAKE_BINARY_DIR}/embed/fonts)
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

