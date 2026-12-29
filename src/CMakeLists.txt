


# Libraries that were once submodules (their history is merged in): the
# GUI's character grid, also in a browser, and the language server client.
add_subdirectory(matrix-screen)
# In the browser without processes: for servers the page gives
# (docs/embed-design.md "Language servers")
add_subdirectory(lsp-client)

add_subdirectory(plugin)

# ------------- version ----------------------------------
# Written at every build (the commit may change without CMake running), but
# only changed when the version is (cmake/medit-version.cmake).
set(MEDIT_VERSION_CPP ${CMAKE_CURRENT_BINARY_DIR}/generated/version.cpp)
add_custom_target(
    medit_version
    BYPRODUCTS ${MEDIT_VERSION_CPP}
    COMMAND ${CMAKE_COMMAND}
        -DSOURCE_DIR=${CMAKE_SOURCE_DIR}
        -DOUTPUT=${MEDIT_VERSION_CPP}
        -DMAJOR=${medit_VERSION_MAJOR}
        -DMINOR=${medit_VERSION_MINOR}
        -DSTEP=${medit_VERSION_PATCH}
        -P ${CMAKE_SOURCE_DIR}/cmake/medit-version.cmake
    COMMENT "medit's version"
    VERBATIM)

# ------------- shared files ----------------------------
add_library(
    medit_core
    STATIC
    ${MEDIT_VERSION_CPP}
    core/coreenvironment.cpp
    core/files.cpp # Cannot be put in core.cpp for some reason
    core.cpp
    text.cpp
    files/file.cpp
    files/localfilesystem.cpp
    files/restrictedfilesystem.cpp
    script/ienvironment.cpp
    files/memoryfilesystem.cpp
    )

target_link_libraries(
    medit_core
    PUBLIC
    medit_common
    )
add_dependencies(medit_core medit_version)


# ------------------------- gui screen --------------------

add_library(
    medit_sdl_screen
    STATIC
    screen/guiscreen.cpp
    files/fontlocator.cpp
    )


target_link_libraries(
    medit_sdl_screen
    PUBLIC
        medit_common
        medit_core
    PRIVATE
        matrix-screen
    )
if (EMSCRIPTEN)
    # SDL and SDL_ttf from emscripten's ports.
    target_compile_options(medit_sdl_screen PRIVATE -sUSE_SDL=2 -sUSE_SDL_TTF=2)
endif()


# ---------------------- ncurses screen --------------------

if (NOT EMSCRIPTEN)
    set(CURSES_NEED_WIDE TRUE)
    find_package(Curses REQUIRED)
    add_library(
        medit_terminal_screen
        STATIC
        screen/ncursesscreen.cpp
        )

    target_link_libraries(
        medit_terminal_screen
        PUBLIC
            medit_common
            medit_core
        PRIVATE
            ${CURSES_LIBRARIES}
        )
    target_include_directories(medit_terminal_screen PRIVATE ${CURSES_INCLUDE_DIRS})
endif()

# --------------------- remote screen ----------------------

add_library(
    medit_remote_screen
    STATIC
    remote_screen.cpp
    )

target_link_libraries(
    medit_remote_screen
    PUBLIC
        medit_common
        medit_core
        # nlohmann_json::nlohmann_json
    PRIVATE
    )

if (NOT EMSCRIPTEN)
    # The thin client can draw in the terminal (thinmain.cpp)
    target_link_libraries(medit_remote_screen PRIVATE medit_terminal_screen)
endif()

# ---------------------- help text ------------------------
# docs/help.md as a string in medit (helpText()); configured again when it
# changes.
file(READ ${CMAKE_SOURCE_DIR}/docs/help.md MEDIT_HELP_TEXT)
configure_file(help.cpp.in ${CMAKE_CURRENT_BINARY_DIR}/generated/help.cpp @ONLY)
set_property(
    DIRECTORY
    APPEND
    PROPERTY CMAKE_CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/docs/help.md)

# ---------------------- master lib ------------------------
add_library(
    lib_medit
    STATIC
    ${CMAKE_CURRENT_BINARY_DIR}/generated/help.cpp
    keys/keymap.cpp
    syntax/basichighligting.cpp
    syntax/markdownnavigation.cpp
    syntax/markdownhighlighting.cpp
    syntax/matsprakhighlighting.cpp
    views.cpp
    modes.cpp
    script.cpp
    navigation/headernavigation.cpp
    completion/autocomplete.cpp
    screen/draw.cpp
    screen/linuxterminalscreen.cpp
    screen/canvasscreen.cpp
    screen/browserkeys.cpp
    screen/bufferedscreen.cpp
    )

target_link_libraries (
    lib_medit
    PUBLIC
    medit_core
    medit_common
    medit_remote_screen
    medit_sdl_screen
    )

if (NOT EMSCRIPTEN)
    target_link_libraries (
        lib_medit
        PUBLIC
        medit_terminal_screen
        )
endif()

target_link_libraries(
    lib_medit
    PRIVATE
    medit_common
    )



