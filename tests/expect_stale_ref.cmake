# A checkout whose remote ref is stale against its remote: the answer names the ref, its commit and its fetch day, and
# `tarn index --fetch` changes the answer (Review Focus 1, the merge.yml case). WORK is the case's own folder.

set(git_identity GIT_AUTHOR_NAME=tarn-test GIT_AUTHOR_EMAIL=tarn-test@example.invalid
    GIT_COMMITTER_NAME=tarn-test GIT_COMMITTER_EMAIL=tarn-test@example.invalid)

function(run_git folder)
    execute_process(COMMAND ${CMAKE_COMMAND} -E env ${git_identity} git -C "${folder}" ${ARGN}
        RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE errors)
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "git ${ARGN} in ${folder} failed: ${errors}")
    endif()
    string(STRIP "${output}" output)
    set(git_output "${output}" PARENT_SCOPE)
endfunction()

function(run_tarn)
    execute_process(COMMAND ${CMAKE_COMMAND} -E env "TARN_CACHE=${WORK}/cache" "TARN_STATE=${WORK}/state"
            "${PROGRAM}" ${ARGN}
        WORKING_DIRECTORY "${WORK}" RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE errors)
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "tarn ${ARGN} exited ${result}\n${output}${errors}")
    endif()
    set(tarn_output "${output}" PARENT_SCOPE)
endfunction()

function(expect_matches text pattern what)
    if(NOT text MATCHES "${pattern}")
        message(FATAL_ERROR "${what}: no line matches ${pattern}\n${text}")
    endif()
endfunction()

function(expect_lacks text pattern what)
    if(text MATCHES "${pattern}")
        message(FATAL_ERROR "${what}: a line matches ${pattern}\n${text}")
    endif()
endfunction()

file(REMOVE_RECURSE "${WORK}")
file(MAKE_DIRECTORY "${WORK}/remote.git" "${WORK}/seed" "${WORK}/root/org")
run_git("${WORK}/remote.git" init -q --bare -b main)
run_git("${WORK}/seed" init -q -b main)
run_git("${WORK}/seed" config core.autocrlf false)
run_git("${WORK}/seed" remote add origin "${WORK}/remote.git")
file(WRITE "${WORK}/seed/docs/ci.md" "# CI\n\nThe build calls merge.yml from the workflows repo.\n")
run_git("${WORK}/seed" add -A)
run_git("${WORK}/seed" commit -q -m "call merge")
run_git("${WORK}/seed" push -q origin main)
run_git("${WORK}/seed" rev-parse --short=7 HEAD)
set(stale "${git_output}")

run_git("${WORK}/root/org" clone -q "${WORK}/remote.git" app)
run_git("${WORK}/root/org/app" fetch -q)

file(WRITE "${WORK}/seed/docs/ci.md" "# CI\n\nThe build calls promote.yml from the workflows repo.\n")
run_git("${WORK}/seed" commit -q -a -m "call promote")
run_git("${WORK}/seed" push -q origin main)
run_git("${WORK}/seed" rev-parse --short=7 HEAD)
set(fresh "${git_output}")
string(TIMESTAMP today "%Y-%m-%d" UTC)

run_tarn(index --root "${WORK}/root")
run_tarn(show org/app)
expect_matches("${tarn_output}" "main at ${stale} \\(refs/remotes/origin/main, fetched ${today}\\)" "before the fetch")
expect_matches("${tarn_output}" "^scope: repo org/app, 1 repo, branch development else default, fetched ${today}\n"
    "the first line before the fetch")
run_tarn(ask merge --all)
expect_matches("${tarn_output}" "org/app/docs/ci.md:1" "ask merge before the fetch")

run_tarn(index --fetch)
run_tarn(show org/app)
expect_matches("${tarn_output}" "main at ${fresh} \\(refs/remotes/origin/main, fetched ${today}\\)" "after the fetch")
run_tarn(ask merge --all)
expect_lacks("${tarn_output}" "org/app/docs/ci.md" "ask merge after the fetch")
run_tarn(ask promote --all)
expect_matches("${tarn_output}" "org/app/docs/ci.md:1" "ask promote after the fetch")
