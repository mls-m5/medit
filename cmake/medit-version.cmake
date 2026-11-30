# Writes OUTPUT, medit's version as C++ (see src/core/version.h): the numbers
# from project(VERSION) and the commit with -dirty for uncommitted changes.
# Run at every build; the file is only written when its text changes, so an
# unchanged version rebuilds nothing.
#
# cmake -DSOURCE_DIR=... -DOUTPUT=... -DMAJOR=0 -DMINOR=1 -DSTEP=0 -P this

set(build "unknown")
find_package(Git QUIET)
if (GIT_FOUND)
    execute_process(
        COMMAND ${GIT_EXECUTABLE} -C ${SOURCE_DIR} rev-parse --short=7 HEAD
        OUTPUT_VARIABLE hash
        OUTPUT_STRIP_TRAILING_WHITESPACE
        RESULT_VARIABLE failed
        ERROR_QUIET)
    if (NOT failed AND hash)
        set(build "${hash}")
        # Changes to tracked files; new files that are not added don't count
        execute_process(
            COMMAND ${GIT_EXECUTABLE} -C ${SOURCE_DIR} diff --quiet HEAD --
            RESULT_VARIABLE changed
            ERROR_QUIET)
        if (changed)
            set(build "${build}-dirty")
        endif()
    endif()
endif()

set(text "// Written by cmake/medit-version.cmake at build time
#include \"core/version.h\"

const Version &meditVersion() {
    static const auto version = Version{${MAJOR}, ${MINOR}, ${STEP}, \"${build}\"};
    return version;
}
")

if (EXISTS ${OUTPUT})
    file(READ ${OUTPUT} old)
endif()
if (NOT "${old}" STREQUAL "${text}")
    file(WRITE ${OUTPUT} "${text}")
endif()
