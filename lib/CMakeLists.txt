
if (CMAKE_VERSION VERSION_GREATER_EQUAL "3.24.0")
                cmake_policy(SET CMP0135 NEW)
endif()

# The GUI screen draws with it, also in a browser (SDL's emscripten port).
add_subdirectory(matrix-screen)
if (NOT EMSCRIPTEN)
    add_subdirectory(lsp-client)
endif()

# --- nlohmann json ---------------------

include(FetchContent)
FetchContent_Declare(
    json
    URL https://github.com/nlohmann/json/releases/download/v3.12.0/json.tar.xz)
FetchContent_MakeAvailable(json)

# --- json.h ----------------------------

add_subdirectory(json.h)
# As system headers: medit's warnings are for medit's own code.
get_target_property(JSON_H_INCLUDES json INTERFACE_INCLUDE_DIRECTORIES)
set_target_properties(
    json
    PROPERTIES INTERFACE_SYSTEM_INCLUDE_DIRECTORIES "${JSON_H_INCLUDES}")

# --- Threads ---------------------------

find_package (Threads)

# --- lua -------------------------------

#file(
#    GLOB
#    LUA_FILES
#    "lua/*.c"
#    )

#add_library(
#    lua
#    ${LUA_FILES}
#    )

#target_include_directories(
#    lua
#    PUBLIC
#    lua
#    )

# --- sol2 ---------------------------

#add_subdirectory(sol2)


