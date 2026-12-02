# `tarn index --fetch` lists every org through naula, an external program found on PATH, and `map` shows a listed repo
# with no checkout as not on disk; without naula it says it cannot list the org. PROGRAM is tarn, STUB the folder
# holding the stub naula, WORK an empty folder.
set(git_identity GIT_AUTHOR_NAME=tarn-test GIT_AUTHOR_EMAIL=tarn-test@example.invalid
    GIT_COMMITTER_NAME=tarn-test GIT_COMMITTER_EMAIL=tarn-test@example.invalid)
file(REMOVE_RECURSE "${WORK}")
set(repo "${WORK}/root/acme/engine")
file(MAKE_DIRECTORY "${repo}")
foreach(arguments IN ITEMS "init|-q|-b|main" "config|core.autocrlf|false" "remote|add|origin|${WORK}/no-remote")
    string(REPLACE "|" ";" arguments "${arguments}")
    execute_process(COMMAND git -C "${repo}" ${arguments} RESULT_VARIABLE result)
endforeach()
file(WRITE "${repo}/README.md" "A repo.\n")
execute_process(COMMAND ${CMAKE_COMMAND} -E env ${git_identity} git -C "${repo}" add -A)
execute_process(COMMAND ${CMAKE_COMMAND} -E env ${git_identity} git -C "${repo}" commit -q -m fixture)
execute_process(COMMAND git -C "${repo}" remote set-url origin https://github.com/acme/engine.git)
file(WRITE "${WORK}/answer.json"
    "{\"org\":\"acme\",\"complete\":true,\"accounts\":[{\"provider\":\"github\",\"host\":null,\"account\":\"acme\","
    "\"listed\":true,\"anonymous\":false,\"held\":true,\"visibilityKnown\":true}],\"repos\":["
    "{\"id\":\"git:1\",\"name\":\"engine\",\"archived\":false,\"visible\":true,\"homes\":[{\"home\":\"github:1\","
    "\"account\":\"acme\",\"name\":\"engine\",\"archived\":false,\"visible\":true}]},"
    "{\"id\":\"git:2\",\"name\":\"remote-only\",\"archived\":false,\"visible\":false,\"homes\":[{\"home\":\"github:2\","
    "\"account\":\"acme\",\"name\":\"remote-only\",\"archived\":false,\"visible\":false}]}]}\n")
set(path_before "$ENV{PATH}")
if(CMAKE_HOST_WIN32)
    set(with_stub "${STUB};${path_before}")
else()
    set(with_stub "${STUB}:${path_before}")
endif()
if(WORK MATCHES "^/")
    set(nowhere "file://${WORK}/nowhere/")
else()
    set(nowhere "file:///${WORK}/nowhere/")
endif()
file(WRITE "${WORK}/gitconfig" "[url \"${nowhere}\"]
	insteadOf = https://github.com/
")
set(environment "TARN_CACHE=${WORK}/cache" "TARN_STATE=${WORK}/state" "TARN_STUB_NAULA_ANSWER=${WORK}/answer.json"
    "GIT_CONFIG_GLOBAL=${WORK}/gitconfig")
execute_process(COMMAND ${CMAKE_COMMAND} -E env ${environment} "PATH=${with_stub}" "${PROGRAM}" index --fetch
        --root "${WORK}/root"
    RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE errors)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "tarn index --fetch exited ${result}\n${output}${errors}")
endif()
execute_process(COMMAND ${CMAKE_COMMAND} -E env ${environment} "${PROGRAM}" map --all
    RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE errors)
if(NOT output MATCHES "remote-only" OR NOT output MATCHES "not on disk")
    message(FATAL_ERROR "map does not show the repo naula listed and no checkout holds\n${output}${errors}")
endif()
execute_process(COMMAND ${CMAKE_COMMAND} -E env ${environment} "${PROGRAM}" index --fetch --root "${WORK}/root"
    RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE errors)
if(NOT errors MATCHES "tarn cannot list the org acme: naula is not installed")
    message(FATAL_ERROR "without naula, tarn index --fetch did not say it cannot list the org\n${output}${errors}")
endif()
