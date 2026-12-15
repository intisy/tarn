# The top org is the one whose naula listing names no parent: its RULES.md is held to 6144 bytes, any other org's to
# 8192. PROGRAM is tarn, STUB the folder holding the stub naula, TREE the 7000 byte org tree, WORK an empty folder.
file(REMOVE_RECURSE "${WORK}")
file(MAKE_DIRECTORY "${WORK}")
file(COPY "${TREE}/" DESTINATION "${WORK}/docs")
execute_process(COMMAND git init -q WORKING_DIRECTORY "${WORK}/docs" RESULT_VARIABLE result)
execute_process(COMMAND git remote add origin https://github.com/intisy/docs WORKING_DIRECTORY "${WORK}/docs")
set(ENV{TARN_STUB_NAULA_ANSWER} "${WORK}/answer.json")
set(path_before "$ENV{PATH}")
if(CMAKE_HOST_WIN32)
    set(ENV{PATH} "${STUB};${path_before}")
else()
    set(ENV{PATH} "${STUB}:${path_before}")
endif()

function(listing_with parent_member)
    file(WRITE "${WORK}/answer.json"
        "{\"org\":\"intisy\",\"complete\":true,${parent_member}\"accounts\":[{\"provider\":\"github\",\"host\":null,"
        "\"account\":\"intisy\",\"listed\":true,\"anonymous\":false,\"held\":true,\"visibilityKnown\":true}],"
        "\"repos\":[]}\n")
    execute_process(COMMAND "${PROGRAM}" check "${WORK}/docs" RESULT_VARIABLE result OUTPUT_VARIABLE output
        ERROR_VARIABLE errors)
    set(result "${result}" PARENT_SCOPE)
    set(output "${output}${errors}" PARENT_SCOPE)
endfunction()

listing_with("\"parent\":null,")
if(NOT "${result}" STREQUAL "1" OR NOT output MATCHES "refused RULES.md:0 rules-over-budget 7000 bytes, over the budget of 6144"
        OR output MATCHES "budget-layer-unread")
    message(FATAL_ERROR "an org with no parent was not held to 6144 bytes, tarn check exited ${result}:\n${output}")
endif()

listing_with("\"parent\":{\"id\":\"git:1\",\"at\":[\"weivel\"]},")
if(NOT "${result}" STREQUAL "0" OR output MATCHES "rules-over-budget" OR output MATCHES "budget-layer-unread")
    message(FATAL_ERROR "an org with a parent was not held to 8192 bytes, tarn check exited ${result}:\n${output}")
endif()

listing_with("")
if(NOT "${result}" STREQUAL "0" OR output MATCHES "rules-over-budget" OR NOT output MATCHES "budget-layer-unread")
    message(FATAL_ERROR "a listing with no parent member was not read as unread, tarn check exited ${result}:\n${output}")
endif()

listing_with("\"parent\":false,")
if(NOT "${result}" STREQUAL "0" OR output MATCHES "rules-over-budget" OR NOT output MATCHES "budget-layer-unread")
    message(FATAL_ERROR "a malformed parent was not read as unread, tarn check exited ${result}:\n${output}")
endif()

# 128 lines of 64 bytes, 8192 bytes once the carriage returns are left out.
string(REPEAT "xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx
" 128 budget_lines)
# file(WRITE) already turns a line feed into CRLF on Windows.
if(CMAKE_HOST_WIN32)
    set(budget_lines_with_carriage_returns "${budget_lines}")
else()
    string(REPLACE "\n" "\r\n" budget_lines_with_carriage_returns "${budget_lines}")
endif()
file(WRITE "${WORK}/docs/RULES.md" "${budget_lines_with_carriage_returns}")
listing_with("\"parent\":{\"id\":\"git:1\",\"at\":[\"weivel\"]},")
if(NOT "${result}" STREQUAL "0" OR output MATCHES "rules-over-budget")
    message(FATAL_ERROR "carriage returns were counted against the budget, tarn check exited ${result}:\n${output}")
endif()

file(WRITE "${WORK}/docs/RULES.md" "${budget_lines_with_carriage_returns}x")
listing_with("\"parent\":{\"id\":\"git:1\",\"at\":[\"weivel\"]},")
if(NOT "${result}" STREQUAL "1" OR NOT output MATCHES "rules-over-budget 8193 bytes")
    message(FATAL_ERROR "one byte over the budget was not refused, tarn check exited ${result}:\n${output}")
endif()
