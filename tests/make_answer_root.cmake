# Builds the fixture root the read commands answer from, with real git checkouts committed at a fixed time, and indexes
# it into the cache folder CACHE with the state folder STATE.

set(git_identity GIT_AUTHOR_NAME=tarn-test GIT_AUTHOR_EMAIL=tarn-test@example.invalid
    GIT_COMMITTER_NAME=tarn-test GIT_COMMITTER_EMAIL=tarn-test@example.invalid
    GIT_AUTHOR_DATE=2026-11-30T12:00:00+0000 GIT_COMMITTER_DATE=2026-11-30T12:00:00+0000)

function(run_git folder)
    execute_process(COMMAND ${CMAKE_COMMAND} -E env ${git_identity} git -C "${folder}" ${ARGN}
        RESULT_VARIABLE result OUTPUT_QUIET ERROR_VARIABLE errors)
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "git ${ARGN} in ${folder} failed: ${errors}")
    endif()
endfunction()

# make_repo(<folder> <remote url or ""> <path> <content> [<path> <content> ...]) commits the files on `main`.
function(make_repo folder url)
    file(MAKE_DIRECTORY "${folder}")
    run_git("${folder}" init -q -b main)
    run_git("${folder}" config core.autocrlf false)
    if(NOT url STREQUAL "")
        run_git("${folder}" remote add origin "${url}")
    endif()
    set(files ${ARGN})
    list(LENGTH files count)
    math(EXPR last "${count} - 1")
    foreach(index RANGE 0 ${last} 2)
        math(EXPR content_index "${index} + 1")
        list(GET files ${index} path)
        list(GET files ${content_index} content)
        file(WRITE "${folder}/${path}" "${content}")
    endforeach()
    run_git("${folder}" add -A)
    run_git("${folder}" commit -q -m "the fixture")
endfunction()

file(REMOVE_RECURSE "${ROOT}" "${CACHE}" "${STATE}")

make_repo("${ROOT}/acme/docs" https://github.com/acme/docs.git
    VERSION "tarn 1\n"
    README.md "# acme\n\nThe acme org. It builds an engine.\n"
    guide/timers.md "# Timers\n\nThe engine reads no clock.\n\n## Timeouts\n\nA timeout is a deadline the host checks when it drains the event queue.\n"
    TASKS.md "# Queue\n\n## Active\n\n### AC-1 Make the engine fast\n- state: open\n- names `acme/engine` and `acme/shared/lib`\n\n### AC-3 Write the release notes\n- state: blocked\n\n## Done\n\n### AC-2 Retire the old engine\n- state: done\n- names `acme/engine`\n"
    FAQ.md "# FAQ\n\n## 1. How does the engine keep time without a clock?\n\nAnswered in:\n\n- [timers](guide/timers.md)\n- [the engine](https://github.com/acme/engine/blob/main/docs/README.md)\n\n## 2. Where are the limits kept?\n\n**Intended.** In [the rules](RULES.md).\n\n**Today, measured 2026-11-30** from [the review](records/2026-11-01-review.md):\n\n- the same, see [the review](records/2026-11-01-review.md)\n\n## 3. How does a timeout fire when the host drains the queue?\n\nIn [timers](guide/timers.md).\n\n## 4. How is a sink's budget watermark chosen?\n\nIn [sinks](guide/sinks.md).\n\n## 5. How does a frame get its checksum seal?\n\nIn [frames](guide/frames.md).\n\n## 6. How does a process reach another process?\n\nIn [links](guide/links.md).\n"
    RULES.md "# Rules\n\n## Limits\n\nEvery limit is kept in milliseconds.\n"
    specs/2026-10-01-old-ticks-design.md "# Old ticks\n\n> **Superseded** 2026-11-01 by `2026-11-01-new-ticks-design.md`.\n\n## Ticks\n\nTicks ticks ticks: the tick counter ticks once per tick of every tick.\n"
    specs/2026-11-01-new-ticks-design.md "# New design\n\nStatus: approved 2026-11-01.\n\n## Design\n\nAlpha beta gamma delta epsilon zeta eta theta iota kappa lambda mu nu xi omicron pi rho sigma tau upsilon phi chi psi omega, and the counter advances once.\n"
    records/2026-11-01-review.md "# Review\n\nThe host drains the event queue and checks each deadline. Limits are kept in seconds.\n"
    specs/2026-11-20-flush-design.md "# Flush\n\nStatus: approved 2026-11-20.\n\n## Flush window\n\nThe flush window batches writes: the flush window closes when the batch fills, and each host sets the flush window size.\n"
    records/2026-11-10-lanes.md "# Lanes\n\nA lane carries one stream of frames.\n"
    guide/frames.md "# Frames\n\nA frame is the unit a lane carries.\n\n## Sending\n\nThe host puts each event frame on the queue in the order the events came.\n\n## Sealing\n\nBefore a frame leaves, its checksum is computed and the seal is written over it.\n"
    guide/links.md "# Links\n\nEvery path one part takes to another.\n\n## Process to process\n\nEach one talks over the relay.\n\n## What is missing\n\nNo relay lets one process reach another process yet, and the relay process is not built.\n"
    guide/hosts.md "# Hosts\n\nA host runs on one machine, and a window of its console shows its state.\n"
    guide/sinks.md "# Sink watermark\n\nThe sink watermark: every sink has a watermark, and the watermark of a sink is its level.\n\n## Order\n\nItems leave the sink in the order they came.\n\n## Budget\n\nEach sink has a budget of bytes it may hold before it stops taking more, and the watermark that sets that budget is chosen from the queue length when the sink opens. It is read once, kept in memory with the other settings of that host, logged at start, compared against the limits the operator wrote down for the machine, and reported in every status line so anyone looking at the console can tell how full each part of the system is at a glance.\n")

make_repo("${ROOT}/acme/engine" https://github.com/acme/engine.git
    docs/VERSION "tarn 1\n"
    docs/README.md "# engine\n\nThe acme engine, written in C. It runs plugins.\n\nSee [the sources](source/src/README.md).\n"
    docs/lanes.md "# Lanes\n\nA lane carries one stream of frames.\n"
    docs/queue.md "# Event queue\n\nThe host drains the event queue on its own thread.\n"
    docs/source/README.md "The engine root.\n"
    docs/source/src/README.md "The engine sources, one file per part.\n"
    notes/scratch.md "# Scratch\n\nAn event noted in passing.\n"
    .github/workflows/ci.yml "jobs:\n  merge:\n    uses: acme/workflows/.github/workflows/merge.yml@main\n    secrets:\n      token: \${{ secrets.DEPLOY_TOKEN }}\n"
    CMakeLists.txt "file(WRITE \${CMAKE_BINARY_DIR}/version.h \"1\")\nset(CORE \${CMAKE_SOURCE_DIR}/siblings/core)\nadd_subdirectory(\${CORE})\nadd_subdirectory(\${SOME_PLACE})\nfile(WRITE generated/version.txt \"1\")\nfile(READ generated/version.txt VERSION)\n"
    tests/CMakeLists.txt "file(WRITE generated/fixture.txt \"x\")\n"
    src/engine.c "void engine_run(void) {}\n")

file(WRITE "${ROOT}/acme/engine/src/engine.c" "void engine_run(void) {}\nvoid engine_stop(void) {}\n")
run_git("${ROOT}/acme/engine" add -A)
execute_process(COMMAND ${CMAKE_COMMAND} -E env ${git_identity} GIT_AUTHOR_DATE=2026-12-01T12:00:00+0000
        GIT_COMMITTER_DATE=2026-12-01T12:00:00+0000 git -C "${ROOT}/acme/engine" commit -q -m "stop the engine"
    RESULT_VARIABLE result ERROR_VARIABLE errors)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "the second commit of acme/engine failed: ${errors}")
endif()

make_repo("${ROOT}/acme/shared/lib" https://github.com/acme/lib.git
    docs/README.md "Shared helpers for the engine. Its build is described in [the engine's sources](https://github.com/acme/engine/tree/main/src).\n"
    package.json "{\"dependencies\": {\"engine\": \"github:acme/engine#0123456789abcdef0123456789abcdef01234567\"}}\n"
    CMakeLists.txt "add_subdirectory(\${CMAKE_SOURCE_DIR}/siblings/engine)\n"
    lib.c "/* engine_start is only named here */\n#define START engine_run()\n")

make_repo("${ROOT}/acme/beta/tool" https://github.com/beta/tool.git
    docs/README.md "to write\n")

make_repo("${ROOT}/solo/tool" https://github.com/solo/tool.git
    docs/README.md "The solo tool, a second repo named tool.\n")

make_repo("${ROOT}/solo/notes" ""
    README.md "# notes\n\nLoose notes.\n")

make_repo("${ROOT}/kit" https://github.com/kit/kit.git
    .gitignore "parts/\n"
    README.md "# kit\n\nA superproject holding its parts.\n")

make_repo("${ROOT}/kit/parts" https://github.com/kit/parts.git
    docs/README.md "The parts, scripted in Python.\n"
    build.py "print(1)\n")

execute_process(COMMAND ${CMAKE_COMMAND} -E env "TARN_CACHE=${CACHE}" "TARN_STATE=${STATE}"
        "${PROGRAM}" index --root "${ROOT}"
    RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE errors)
if(NOT result EQUAL 0 OR NOT output MATCHES "8 repos read, 0 unchanged, 0 failed")
    message(FATAL_ERROR "tarn index --root ${ROOT} exited ${result}\n${output}${errors}")
endif()
