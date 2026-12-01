# `tarn check` builds its index in a fresh folder under the temporary folder and deletes it afterwards, and never opens
# the cache or state place: TARN_CACHE names a file it must leave as it was and TARN_STATE a path it must not create,
# while the name-gone finding shows the index was built. WORK is the case's own folder.

set(failures "")

function(git_in folder)
    execute_process(COMMAND git -C "${folder}" ${ARGN} RESULT_VARIABLE result ERROR_VARIABLE errors)
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "git ${ARGN} failed in ${folder}: ${errors}")
    endif()
endfunction()

file(REMOVE_RECURSE "${WORK}")
set(repo "${WORK}/repo")
file(MAKE_DIRECTORY "${repo}" "${WORK}/temporary")
git_in("${repo}" init -q -b main)
git_in("${repo}" config core.autocrlf false)
file(WRITE "${repo}/docs/VERSION" "tarn 1\n")
file(WRITE "${repo}/docs/README.md" "The repo. Call `old_start` first.\n")
file(WRITE "${repo}/include/start.h" "int old_start(void);\n")
git_in("${repo}" add -A)
git_in("${repo}" commit -q -m "the first version")
file(WRITE "${repo}/include/start.h" "int new_start(void);\n")
git_in("${repo}" commit -q -a -m "rename the start")

set(cache_file "${WORK}/cache-file")
file(WRITE "${cache_file}" "not an index\n")
file(TIMESTAMP "${cache_file}" written_before "%Y-%m-%dT%H:%M:%S" UTC)

execute_process(COMMAND ${CMAKE_COMMAND} -E env "TARN_CACHE=${cache_file}" "TARN_STATE=${WORK}/state"
        "TMPDIR=${WORK}/temporary" "TEMP=${WORK}/temporary" "TMP=${WORK}/temporary" "${PROGRAM}" check "${repo}"
    RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE errors)

if(NOT result EQUAL 1)
    string(APPEND failures "tarn check exited ${result}, expected 1\n")
endif()
if(NOT output MATCHES "refused docs/README\\.md:1 name-gone ")
    string(APPEND failures "no name-gone finding, so no index was built\n")
endif()
file(READ "${cache_file}" cache_content)
file(TIMESTAMP "${cache_file}" written_after "%Y-%m-%dT%H:%M:%S" UTC)
if(NOT cache_content STREQUAL "not an index\n" OR NOT written_before STREQUAL written_after)
    string(APPEND failures "the cache place was touched\n")
endif()
if(EXISTS "${WORK}/state")
    string(APPEND failures "the state place was created\n")
endif()
file(GLOB left "${WORK}/temporary/*")
if(left)
    string(APPEND failures "the index folder was left behind: ${left}\n")
endif()

execute_process(COMMAND ${CMAKE_COMMAND} -E env "TARN_CACHE=${WORK}/cache-folder" "TARN_STATE=${WORK}/state"
        "TMPDIR=${WORK}/temporary" "TEMP=${WORK}/temporary" "TMP=${WORK}/temporary" "${PROGRAM}" check "${repo}"
    RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE errors)
if(EXISTS "${WORK}/cache-folder" OR EXISTS "${WORK}/state")
    string(APPEND failures "a check created the cache or state place\n")
endif()

if(NOT failures STREQUAL "")
    message(FATAL_ERROR "${failures}${output}${errors}")
endif()
