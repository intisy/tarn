# A repo with one object git cannot read: `tarn index` counts it in its summary, and `map` and `show` mark the repo
# with it while the rest of the repo is indexed. WORK is the case's own folder.

set(git_identity GIT_AUTHOR_NAME=tarn-test GIT_AUTHOR_EMAIL=tarn-test@example.invalid
    GIT_COMMITTER_NAME=tarn-test GIT_COMMITTER_EMAIL=tarn-test@example.invalid)
set(failures "")

function(git)
    execute_process(COMMAND ${CMAKE_COMMAND} -E env ${git_identity} git -C "${WORK}/root/org/app" ${ARGN}
        RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE errors OUTPUT_STRIP_TRAILING_WHITESPACE)
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "git ${ARGN} failed: ${errors}")
    endif()
    set(git_output "${output}" PARENT_SCOPE)
endfunction()

function(run_tarn)
    execute_process(COMMAND ${CMAKE_COMMAND} -E env "TARN_CACHE=${WORK}/cache" "TARN_STATE=${WORK}/state"
            "${PROGRAM}" ${ARGN}
        WORKING_DIRECTORY "${WORK}" RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE errors)
    if(NOT result EQUAL 0)
        set(failures "${failures}tarn ${ARGN} exited ${result}\n${output}${errors}\n" PARENT_SCOPE)
    endif()
    set(tarn_output "${output}${errors}" PARENT_SCOPE)
endfunction()

function(expect_in text pattern what)
    if(NOT text MATCHES "${pattern}")
        set(failures "${failures}${what}: nothing matches ${pattern}\n${text}\n" PARENT_SCOPE)
    endif()
endfunction()

file(REMOVE_RECURSE "${WORK}")
file(MAKE_DIRECTORY "${WORK}/root/org/app/src" "${WORK}/root/org/app/docs")
git(init -q -b main)
git(config core.autocrlf false)
file(WRITE "${WORK}/root/org/app/src/lost.c" "int lost_symbol;\n")
file(WRITE "${WORK}/root/org/app/docs/README.md" "# App\n\nThe app that lost an object.\n")
git(add -A)
git(commit -q -m fixture)
git(rev-parse HEAD:src/lost.c)
string(SUBSTRING "${git_output}" 0 2 folder)
string(SUBSTRING "${git_output}" 2 -1 name)
set(object "${WORK}/root/org/app/.git/objects/${folder}/${name}")
file(REMOVE "${object}")
file(WRITE "${object}" "")

run_tarn(index --root "${WORK}/root")
expect_in("${tarn_output}" "1 repos read, 0 unchanged, 0 failed" "the repo is read")
expect_in("${tarn_output}" ", 1 object unreadable" "the summary counts the object")
run_tarn(map --all)
expect_in("${tarn_output}" "repo  org/app  The app that lost an object\\.  [^\n]*1 object unreadable" "map marks the repo")
run_tarn(show org/app)
expect_in("${tarn_output}" "1 object unreadable" "show marks the repo")

if(NOT failures STREQUAL "")
    message(FATAL_ERROR "${failures}")
endif()
