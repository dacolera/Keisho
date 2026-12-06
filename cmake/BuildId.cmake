# Writes build_id.h with the checkout's `git describe`, at build time, so the
# identifier is the commit that was compiled and not the one that was
# configured. Run as a script: cmake -DSOURCE_DIR=... -DOUTPUT=... -P BuildId.cmake
#
# The updater (src/osd/updater.h) compares this with a channel's manifest to
# know whether the running program is the channel's.
find_package(Git QUIET)
set(build_id "unknown")
if(GIT_FOUND)
    execute_process(
        COMMAND "${GIT_EXECUTABLE}" describe --always --dirty --abbrev=12
        WORKING_DIRECTORY "${SOURCE_DIR}"
        OUTPUT_VARIABLE described
        OUTPUT_STRIP_TRAILING_WHITESPACE
        ERROR_QUIET
        RESULT_VARIABLE failed)
    if(NOT failed AND described)
        set(build_id "${described}")
    endif()
endif()
set(content "#pragma once\n#define SM2_BUILD_ID \"${build_id}\"\n")
set(current "")
if(EXISTS "${OUTPUT}")
    file(READ "${OUTPUT}" current)
endif()
if(NOT current STREQUAL content)
    file(WRITE "${OUTPUT}" "${content}")
endif()
