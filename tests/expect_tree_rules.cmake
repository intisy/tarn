# The rules a real tree needs beyond the answer fixture: a repo under a `vendor` folder is listed with its remote and
# never read, a name four repos share names none of them, a task naming `a/xzy` does not name `a/x_y`, and
# `tarn index --repo` reads the repo's place from the index without walking the root, and places a new clone under
# the root by the folder convention of its org alone. WORK is the case's own folder.

set(git_identity GIT_AUTHOR_NAME=tarn-test GIT_AUTHOR_EMAIL=tarn-test@example.invalid
    GIT_COMMITTER_NAME=tarn-test GIT_COMMITTER_EMAIL=tarn-test@example.invalid)

function(run_git folder)
    execute_process(COMMAND ${CMAKE_COMMAND} -E env ${git_identity} git -C "${folder}" ${ARGN}
        RESULT_VARIABLE result OUTPUT_QUIET ERROR_VARIABLE errors)
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "git ${ARGN} in ${folder} failed: ${errors}")
    endif()
endfunction()

function(make_repo folder url path content)
    file(MAKE_DIRECTORY "${folder}")
    run_git("${folder}" init -q -b main)
    run_git("${folder}" config core.autocrlf false)
    if(NOT url STREQUAL "")
        run_git("${folder}" remote add origin "${url}")
    endif()
    file(WRITE "${folder}/${path}" "${content}")
    run_git("${folder}" add -A)
    run_git("${folder}" commit -q -m "the fixture")
endfunction()

function(run_tarn expected)
    execute_process(COMMAND ${CMAKE_COMMAND} -E env "TARN_CACHE=${WORK}/cache" "TARN_STATE=${WORK}/state"
            "${PROGRAM}" ${ARGN}
        WORKING_DIRECTORY "${WORK}" RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE errors)
    if(NOT result EQUAL expected)
        set(failures "${failures}tarn ${ARGN} exited ${result}, expected ${expected}\n${output}${errors}\n" PARENT_SCOPE)
    endif()
    set(tarn_output "${output}" PARENT_SCOPE)
endfunction()

set(failures "")

function(expect_matches pattern what)
    if(NOT tarn_output MATCHES "${pattern}")
        set(failures "${failures}${what}: nothing matches ${pattern}\n${tarn_output}\n" PARENT_SCOPE)
    endif()
endfunction()

function(expect_lacks pattern what)
    if(tarn_output MATCHES "${pattern}")
        set(failures "${failures}${what}: something matches ${pattern}\n${tarn_output}\n" PARENT_SCOPE)
    endif()
endfunction()

file(REMOVE_RECURSE "${WORK}")
set(root "${WORK}/root")
make_repo("${root}/a/app" https://github.com/a/app.git docs/README.md "The app.\n")
make_repo("${root}/a/x_y" https://github.com/a/x_y.git docs/README.md "The x y repo.\n")
make_repo("${root}/a/vendor/lib" https://github.com/someone/lib.git docs/README.md "A library someone else writes.\n")
make_repo("${root}/b/docs" https://github.com/b/docs.git README.md "The b docs.\n")
make_repo("${root}/c/docs" https://github.com/c/docs.git README.md "The c docs.\n")
make_repo("${root}/d/docs" https://github.com/d/docs.git README.md "The d docs.\n")
make_repo("${root}/a/docs" https://github.com/a/docs.git TASKS.md
    "# Queue\n\n## Active\n\n### A-1 Fix the docs\n- state: open\n- names `a/docs`\n\n### A-2 Rename\n- state: open\n- names `a/xzy`\n")

run_tarn(0 index --root "${root}")
run_tarn(0 map --all)
expect_matches("repo  a/vendor/lib  vendored  https://github.com/someone/lib\\.git\n" "map lists a vendored repo")
run_tarn(0 ask "which tasks name docs" --all)
expect_matches("read as  sections  " "a name four repos share")
expect_lacks("names a/docs" "a name four repos share")
run_tarn(0 show a/x_y)
expect_lacks("A-2" "a task naming a/xzy")

make_repo("${root}/a/new" https://github.com/a/new.git README.md "New.\n")
string(TIMESTAMP started "%s")
run_tarn(0 index --repo "${root}/a/app")
string(TIMESTAMP finished "%s")
math(EXPR seconds "${finished} - ${started}")
message(STATUS "tarn index --repo of an unchanged repo took ${seconds} s")
make_repo("${root}/b/other" https://github.com/b/other.git README.md "Other.\n")
make_repo("${root}/a/fresh/inner" https://github.com/a/inner.git docs/README.md "Inner.\n")
make_repo("${WORK}/outside" https://github.com/a/outside.git README.md "Outside.\n")
run_tarn(0 index --repo "${root}/a/new")
run_tarn(0 index --repo "${root}/a/fresh/inner/docs")
run_tarn(2 index --repo "${WORK}/outside")
run_tarn(0 map --all)
expect_matches("repo  a/new  " "index --repo placed a new clone under the root")
expect_matches("group  a/fresh  by group\n +repo  a/fresh/inner  " "index --repo placed a new clone by the convention")
expect_lacks("b/other" "index --repo walked the root")
expect_lacks("outside" "index --repo placed a folder outside the root")
run_tarn(0 show a/new)
expect_matches("doc  a/new/README\\.md" "index --repo read the new clone")
if(NOT failures STREQUAL "")
    message(FATAL_ERROR "${failures}")
endif()
