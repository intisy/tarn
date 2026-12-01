# `tarn check` asks git about a tree's history; a `git` in the folder it is started from, or one an empty PATH entry
# would point at, is never the one it runs, even where cmd.exe would search the working folder first. The stub git,
# copied into that folder, logs any call. TREE is a tree whose source docs make the check ask git, STUB the stub, WORK
# the case's own folder.

file(REMOVE_RECURSE "${WORK}")
file(MAKE_DIRECTORY "${WORK}")
get_filename_component(stub_name "${STUB}" NAME)
file(COPY "${STUB}" DESTINATION "${WORK}"
    FILE_PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE GROUP_READ GROUP_EXECUTE WORLD_READ WORLD_EXECUTE)
if(CMAKE_HOST_WIN32)
    set(ENV{PATH} "$ENV{PATH};")
else()
    set(ENV{PATH} ":$ENV{PATH}")
endif()
unset(ENV{NoDefaultCurrentDirectoryInExePath})
set(ENV{TARN_STUB_GIT_LOG} "${WORK}/git.log")
execute_process(COMMAND "${PROGRAM}" check --warn-only "${TREE}" WORKING_DIRECTORY "${WORK}"
    RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE errors)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "tarn check exited ${result}\n${output}${errors}")
endif()
if(EXISTS "${WORK}/git.log")
    file(READ "${WORK}/git.log" logged)
    message(FATAL_ERROR "tarn check ran the ${stub_name} in its working folder:\n${logged}")
endif()
