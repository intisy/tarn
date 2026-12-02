# The checked repo's org comes from naula, run as an external program found on PATH, and what it lists is the
# snapshot: a public tree naming a repo naula could not call visible is refused. Without naula the check says it cannot
# list the org and skips the rules that need it, and never reaches a host itself.
# PROGRAM is tarn, STUB the folder holding the stub naula, TREE the tree to check, WORK an empty folder.
file(REMOVE_RECURSE "${WORK}")
file(MAKE_DIRECTORY "${WORK}/remotes")
file(COPY "${TREE}/" DESTINATION "${WORK}/public")
execute_process(COMMAND git init -q WORKING_DIRECTORY "${WORK}/public" RESULT_VARIABLE result)
execute_process(COMMAND git remote add origin https://github.com/intisy/public WORKING_DIRECTORY "${WORK}/public")
if(WORK MATCHES "^/")
    set(remotes "file://${WORK}/remotes/")
else()
    set(remotes "file:///${WORK}/remotes/")
endif()
file(WRITE "${WORK}/gitconfig" "[url \"${remotes}\"]\n\tinsteadOf = https://github.com/\n")
set(ENV{GIT_CONFIG_GLOBAL} "${WORK}/gitconfig")
file(WRITE "${WORK}/answer.json"
    "{\"org\":\"intisy\",\"complete\":true,\"accounts\":[{\"provider\":\"github\",\"host\":null,\"account\":\"intisy\","
    "\"listed\":true,\"anonymous\":false,\"held\":true,\"visibilityKnown\":true}],\"repos\":["
    "{\"id\":\"git:1\",\"name\":\"public\",\"archived\":false,\"visible\":true,\"homes\":[{\"home\":\"github:1\","
    "\"account\":\"intisy\",\"name\":\"public\",\"archived\":false,\"visible\":true}]},"
    "{\"id\":\"git:2\",\"name\":\"secret\",\"archived\":false,\"visible\":false,\"homes\":[{\"home\":\"github:2\","
    "\"account\":\"intisy\",\"name\":\"secret\",\"archived\":false,\"visible\":false}]}]}\n")
set(ENV{TARN_STUB_NAULA_ANSWER} "${WORK}/answer.json")
set(ENV{TARN_STUB_NAULA_LOG} "${WORK}/naula.log")
set(path_before "$ENV{PATH}")
if(CMAKE_HOST_WIN32)
    set(ENV{PATH} "${STUB};${path_before}")
else()
    set(ENV{PATH} "${STUB}:${path_before}")
endif()
execute_process(COMMAND "${PROGRAM}" check "${WORK}/public" RESULT_VARIABLE result OUTPUT_VARIABLE output
    ERROR_VARIABLE errors)
if(NOT "${result}" STREQUAL "1" OR NOT output MATCHES "public-names-private names intisy/secret")
    message(FATAL_ERROR "with naula listing intisy/secret as not visible, tarn check exited ${result}:\n${output}${errors}")
endif()
file(READ "${WORK}/naula.log" logged)
if(NOT logged MATCHES "^repos\\|intisy\\|--json")
    message(FATAL_ERROR "tarn did not ask naula for the org's repos as JSON: ${logged}")
endif()
set(ENV{PATH} "${path_before}")
execute_process(COMMAND "${PROGRAM}" check "${WORK}/public" RESULT_VARIABLE result OUTPUT_VARIABLE output
    ERROR_VARIABLE errors)
if(NOT "${result}" STREQUAL "0" OR NOT output MATCHES "org-unlisted tarn cannot list the org intisy: naula is not installed")
    message(FATAL_ERROR "without naula, tarn check exited ${result} and did not say it cannot list the org:\n${output}${errors}")
endif()
