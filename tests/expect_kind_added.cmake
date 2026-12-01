# Adding a fact kind is one extractor file and one kinds.def line (spec 6.1): a copy of the sources gains exactly
# those two changes, builds, and `tarn query` answers the new kind in text and JSON. SOURCE is the project, FIXTURE
# the extractor file, WORK the case's own folder; GENERATOR, CONFIG and the compiler settings are the parent build's.

function(run folder)
    execute_process(COMMAND ${ARGN} WORKING_DIRECTORY "${folder}" RESULT_VARIABLE result OUTPUT_VARIABLE output
        ERROR_VARIABLE errors)
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "${ARGN} failed in ${folder}: ${result}\n${output}${errors}")
    endif()
    set(run_output "${output}" PARENT_SCOPE)
endfunction()

function(run_tarn)
    run("${WORK}" ${CMAKE_COMMAND} -E env "TARN_CACHE=${WORK}/cache" "TARN_STATE=${WORK}/state" "${program}" ${ARGN})
    set(tarn_output "${run_output}" PARENT_SCOPE)
endfunction()

function(expect_matches text pattern what)
    if(NOT text MATCHES "${pattern}")
        message(FATAL_ERROR "${what}: nothing matches ${pattern}\n${text}")
    endif()
endfunction()

file(REMOVE_RECURSE "${WORK}")
set(tree "${WORK}/tree")
file(MAKE_DIRECTORY "${tree}")
foreach(part CMakeLists.txt cmake src tests vendor)
    file(COPY "${SOURCE}/${part}" DESTINATION "${tree}")
endforeach()
run("${tree}" git init -q -b main)
run("${tree}" git config core.autocrlf false)
run("${tree}" git add -A)
run("${tree}" git commit -q -m "the sources as they are")

file(COPY "${FIXTURE}" DESTINATION "${tree}/src/extractors")
file(APPEND "${tree}/src/kinds.def" "TARN_KIND(fixture_kind, \"fixture-kind\", \"fixture\", \"word\")\n")
run("${tree}" git status --porcelain --untracked-files=all)
if(NOT run_output STREQUAL " M src/kinds.def\n?? src/extractors/fixture.c\n")
    message(FATAL_ERROR "adding a kind changed more than one file and one line:\n${run_output}")
endif()

set(configure_options -G "${GENERATOR}" "-DCMAKE_C_COMPILER=${C_COMPILER}" "-DCMAKE_BUILD_TYPE=${CONFIG}")
if(NOT C_FLAGS STREQUAL "")
    list(APPEND configure_options "-DCMAKE_C_FLAGS=${C_FLAGS}")
endif()
if(NOT LINKER_FLAGS STREQUAL "")
    list(APPEND configure_options "-DCMAKE_EXE_LINKER_FLAGS=${LINKER_FLAGS}")
endif()
run("${WORK}" ${CMAKE_COMMAND} -S "${tree}" -B "${WORK}/build" ${configure_options})
run("${WORK}" ${CMAKE_COMMAND} --build "${WORK}/build" --config "${CONFIG}" --target tarn)
file(GLOB program "${WORK}/build/${CONFIG}/tarn.exe" "${WORK}/build/tarn.exe" "${WORK}/build/tarn")
list(GET program 0 program)

set(app "${WORK}/root/org/app")
file(MAKE_DIRECTORY "${app}")
run("${app}" git init -q -b main)
run("${app}" git config core.autocrlf false)
file(WRITE "${app}/notes.fixture" "alpha\nbeta\n")
run("${app}" git add -A)
run("${app}" git commit -q -m "the fixture")

run_tarn(index --root "${WORK}/root")
run_tarn(query "? fixture-kind ?" --all)
expect_matches("${tarn_output}"
    "org/app  fixture-kind  alpha  word=alpha  branch=main  commit_id=[0-9a-f]+  extractor=fixture  org/app/notes\\.fixture:1\n"
    "the text answer")
expect_matches("${tarn_output}" "org/app  fixture-kind  beta  word=beta  .* org/app/notes\\.fixture:2\n" "the second fact")
run_tarn(query "? fixture-kind beta" --all --json)
expect_matches("${tarn_output}" "\"kind\": \"fixture-kind\", \"object\": \"beta\", \"word\": \"beta\"" "the JSON answer")
