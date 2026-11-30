if(NOT KEEP_WORK)
    file(REMOVE_RECURSE "${WORK}")
endif()
file(MAKE_DIRECTORY "${WORK}")
execute_process(COMMAND ${CMAKE_COMMAND} -E env "TARN_CACHE=${WORK}/tarn-cache" "TARN_STATE=${WORK}/tarn-state"
        "${PROGRAM}" "${CASE}" "${WORK}"
    RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE errors)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "${CASE} exited ${result}\n${output}${errors}")
endif()
