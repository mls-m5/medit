cmake_minimum_required(VERSION 3.23)
project(vb6-script-2022)

enable_testing()

add_executable(
    medit_tests
    tests.cpp
    mls-unit-test/test_main.cpp
)

target_include_directories(medit_tests PRIVATE tests)

target_compile_features(
    medit_tests
    PRIVATE
    cxx_std_17
    )

target_link_libraries(
    medit_tests
    PUBLIC
    medit_common
    lib_medit
    medit_plugins
    )

# The mocks are declared as MOCK_METHOD(...); with a semicolon. On the
# sources, as those options come after medit_warnings' -Wextra-semi.
get_target_property(MEDIT_TEST_SOURCES medit_tests SOURCES)
set_source_files_properties(
    ${MEDIT_TEST_SOURCES}
    PROPERTIES COMPILE_OPTIONS -Wno-extra-semi)

target_include_directories(
    medit_tests
    PUBLIC
    .
    ../src
    )

# Each test in a process of its own, as many at a time as there are
# hardware threads (see mls-unit-test's -j).
add_test(NAME medit_tests
    COMMAND medit_tests -j
    )

# The tests read these from the build directory: copy them again when one is
# added, removed or changed.
file(GLOB_RECURSE MEDIT_TEST_RESOURCES CONFIGURE_DEPENDS res/*)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    ${MEDIT_TEST_RESOURCES})
file(
    COPY res
    DESTINATION test
    )


if (ENABLE_LEGACY_CLANG_PLUGIN)
    test(clang_autocomplete)
    test(clanghighlighting)
endif()
