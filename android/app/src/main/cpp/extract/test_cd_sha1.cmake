string(RANDOM LENGTH 12 run_id)
set(test_dir "${CMAKE_CURRENT_BINARY_DIR}/cd_sha1_test_${run_id}")
file(MAKE_DIRECTORY "${test_dir}")

# Track 2 starts at a nonzero sector in the first BIN. Track 3 switches to a different source and
# sector size
execute_process(COMMAND "${CUE_TEST}" --write-cli-fixtures WORKING_DIRECTORY "${test_dir}"
                RESULT_VARIABLE result)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "Could not build test ISO tracks")
endif()
execute_process(
    COMMAND "${CMAKE_COMMAND}" -E cat first.iso second.iso WORKING_DIRECTORY "${test_dir}"
    OUTPUT_FILE "${test_dir}/data.bin" RESULT_VARIABLE result)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "Could not assemble multi-track BIN")
endif()
file(SIZE "${test_dir}/first.iso" size)
math(EXPR offset "${size} / 2048")
file(SHA1 "${test_dir}/first.iso" data_sha1)
file(SHA1 "${test_dir}/second.iso" next_sha1)
string(REPEAT "Audio0123456789b" 44100 audio)
file(WRITE "${test_dir}/audio.bin" "${audio}")
file(SHA1 "${test_dir}/audio.bin" audio_sha1)
file(
    WRITE "${test_dir}/disc.cue"
    "FILE \"data.bin\" BINARY\n  TRACK 01 MODE1/2048\n    INDEX 01 00:00:00\n"
    "  TRACK 02 MODE1/2048\n    INDEX 01 00:00:${offset}\n"
    "FILE \"audio.bin\" BINARY\n  TRACK 03 AUDIO\n    INDEX 01 00:00:00\n")

foreach(tool IN ITEMS EXTRACT_CD FINGERPRINT_CD)
    execute_process(
        COMMAND "${${tool}}" "${test_dir}/disc.cue"
        WORKING_DIRECTORY "${test_dir}"
        RESULT_VARIABLE result
        OUTPUT_VARIABLE output
        ERROR_VARIABLE error)
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "${tool} failed: ${output}${error}")
    endif()
    if(NOT output MATCHES "\"track\": 2, \"type\": \"data\", \"sha1\": \"${next_sha1}\"")
        message(FATAL_ERROR "${tool} read the wrong sector range for the second track: ${output}")
    endif()
    foreach(type IN ITEMS data audio)
        if(NOT output MATCHES "\"type\": \"${type}\", \"sha1\": \"${${type}_sha1}\"")
            message(FATAL_ERROR "${tool} ${type} SHA-1 differs from CMake: ${output}")
        endif()
    endforeach()
endforeach()

foreach(name IN ITEMS first second)
    file(READ "${test_dir}/data_tracks/${name}.hog" payload)
    string(TOUPPER "${name}.hog" expected)
    if(NOT payload STREQUAL expected)
        message(FATAL_ERROR "Wrong file contents for ${name}.hog")
    endif()
endforeach()

# A failure must be visible to both the CLI caller and the batch importer
function(expect_extraction_error source destination reason)
    execute_process(
        COMMAND "${EXTRACT_CD}" "${test_dir}/${source}" "${test_dir}/${destination}"
        WORKING_DIRECTORY "${test_dir}"
        RESULT_VARIABLE result
        OUTPUT_VARIABLE output
        ERROR_VARIABLE error)
    if(result EQUAL 0 OR NOT output MATCHES "\"error\": \"${reason}\"")
        message(FATAL_ERROR "${source} did not report '${reason}': ${output}${error}")
    endif()
endfunction()

file(WRITE "${test_dir}/blocked" "occupied")
expect_extraction_error(disc.cue blocked "ISO extraction failed")
expect_extraction_error(first.iso blocked "ISO extraction failed")

# A complete sector range can still lack a readable file catalog
string(REPEAT "x" 40960 invalid)
file(WRITE "${test_dir}/invalid.bin" "${invalid}")
file(WRITE "${test_dir}/invalid.cue"
     "FILE \"invalid.bin\" BINARY\n  TRACK 01 MODE1/2048\n    INDEX 01 00:00:00\n")
expect_extraction_error(invalid.cue output "ISO listing failed")

file(REMOVE_RECURSE "${test_dir}")
