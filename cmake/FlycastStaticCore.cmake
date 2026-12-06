# Folds the archives of a static Flycast build into one relocatable object
# whose only global symbols are the libretro entry points.
#
# Flycast brings its own zlib, zstd, lzma, glslang and more; linked as plain
# archives they would meet Keisho's copies of the same libraries. Hidden
# inside one object they cannot, which is what the version script does for
# the shared library.
#
#   cmake -DBUILD_DIR=<flycast build> -DOUTPUT=<object> -DLINKER=<ld>
#         -DOBJCOPY=<objcopy> -DNM=<nm> -P FlycastStaticCore.cmake

set(entry_points
    retro_set_environment retro_set_video_refresh retro_set_audio_sample
    retro_set_audio_sample_batch retro_set_input_poll retro_set_input_state
    retro_init retro_deinit retro_load_game retro_unload_game
    retro_get_system_av_info retro_set_controller_port_device retro_run
    retro_reset retro_serialize_size retro_serialize retro_unserialize)

file(GLOB_RECURSE archives "${BUILD_DIR}/*.a")
if(NOT archives)
    message(FATAL_ERROR "no archives under ${BUILD_DIR}")
endif()

# The core's own archive goes in whole: the recompilers register themselves
# from static constructors that nothing refers to, and a member nobody refers
# to is not pulled out of an archive. Its dependencies are taken as needed.
set(core "${BUILD_DIR}/flycast_libretro.a")
if(NOT EXISTS "${core}")
    message(FATAL_ERROR "no ${core}")
endif()
list(REMOVE_ITEM archives "${core}")

set(undefined "")
set(keep "")
foreach(name IN LISTS entry_points)
    list(APPEND undefined -u ${name})
    string(APPEND keep "${name}\n")
endforeach()
file(WRITE "${OUTPUT}.keep" "${keep}")

execute_process(
    # --force-group-allocation dissolves the COMDAT groups: left in place,
    # the final link would drop the core's copy of a template Keisho also
    # instantiates, and the core's symbols, now local, would be gone with it.
    COMMAND "${LINKER}" -r --force-group-allocation -o "${OUTPUT}.all" ${undefined}
            --whole-archive "${core}" --no-whole-archive
            --start-group ${archives} --end-group
    RESULT_VARIABLE result)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "partial link of the Flycast core failed")
endif()
execute_process(
    COMMAND "${OBJCOPY}" "--keep-global-symbols=${OUTPUT}.keep" "${OUTPUT}.all" "${OUTPUT}.new"
    RESULT_VARIABLE result)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "could not hide the Flycast core's symbols")
endif()
# GCC's unique symbols (statics of inline functions) stay global through
# that, and the groups that used to merge them are gone: make those weak, so
# they merge with Keisho's again. Only those: weakening everything would also
# weaken the core's references to libc, and a weak reference nothing else
# makes strong can end up bound to address 0.
execute_process(
    COMMAND "${NM}" "${OUTPUT}.new"
    OUTPUT_VARIABLE symbols
    RESULT_VARIABLE result)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "could not list the Flycast core's symbols")
endif()
string(REGEX MATCHALL "[0-9a-f]+ u [^\n]+" unique_lines "${symbols}")
if(unique_lines)
    set(unique "")
    foreach(line IN LISTS unique_lines)
        string(REGEX REPLACE "^[0-9a-f]+ u " "" name "${line}")
        string(APPEND unique "${name}\n")
    endforeach()
    file(WRITE "${OUTPUT}.unique" "${unique}")
    execute_process(
        COMMAND "${OBJCOPY}" "--weaken-symbols=${OUTPUT}.unique" "${OUTPUT}.new"
        RESULT_VARIABLE result)
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "could not weaken the Flycast core's unique symbols")
    endif()
endif()
# The object is replaced only when it changed, so that a build with nothing
# new in the core does not relink the executable.
file(COPY_FILE "${OUTPUT}.new" "${OUTPUT}" ONLY_IF_DIFFERENT)
file(REMOVE "${OUTPUT}.all" "${OUTPUT}.new")
