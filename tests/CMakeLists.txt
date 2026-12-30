set(TARN_TREES ${CMAKE_CURRENT_BINARY_DIR}/trees)
set(TARN_SNAPSHOTS ${CMAKE_CURRENT_SOURCE_DIR}/snapshots)

add_executable(check_test check_test.c test_snapshot.c)
target_link_libraries(check_test PRIVATE tarn_objects)
tarn_strict_warnings(check_test)

add_test(NAME prepare-trees
    COMMAND ${CMAKE_COMMAND}
        -DSOURCE=${CMAKE_CURRENT_SOURCE_DIR}/trees
        -DDESTINATION=${TARN_TREES}
        -P ${CMAKE_CURRENT_SOURCE_DIR}/prepare_trees.cmake)
set_tests_properties(prepare-trees PROPERTIES FIXTURES_SETUP trees)

file(GLOB TARN_CASES LIST_DIRECTORIES true CONFIGURE_DEPENDS RELATIVE ${CMAKE_CURRENT_SOURCE_DIR}/trees
    ${CMAKE_CURRENT_SOURCE_DIR}/trees/*)
foreach(case IN LISTS TARN_CASES)
    add_test(NAME check/${case} COMMAND check_test ${TARN_TREES} ${case} ${TARN_SNAPSHOTS})
    set_tests_properties(check/${case} PROPERTIES FIXTURES_REQUIRED trees)
endforeach()

add_executable(store_smoke_test store_smoke_test.c)
target_link_libraries(store_smoke_test PRIVATE tarn_sqlite)
tarn_strict_warnings(store_smoke_test)
add_test(NAME store/smoke COMMAND store_smoke_test)

function(tarn_test_case program case)
    cmake_parse_arguments(PARSE_ARGV 2 option "KEEP_WORK" "WORK" "")
    if(NOT option_WORK)
        set(option_WORK ${CMAKE_CURRENT_BINARY_DIR}/work/${program}/${case})
    endif()
    add_test(NAME ${program}/${case}
        COMMAND ${CMAKE_COMMAND}
            -DPROGRAM=$<TARGET_FILE:${program}_test>
            -DCASE=${case}
            -DWORK=${option_WORK}
            -DKEEP_WORK=${option_KEEP_WORK}
            -P ${CMAKE_CURRENT_SOURCE_DIR}/run_case.cmake)
endfunction()

add_executable(store_test store_test.c test_assert.c)
target_link_libraries(store_test PRIVATE tarn_objects tarn_sqlite)
tarn_strict_warnings(store_test)
foreach(case IN ITEMS places-on-windows places-on-macos places-on-linux-from-xdg places-on-linux-from-home
        overrides-win-on-every-system refuses-without-a-home root-remembered rebuilt-on-older-schema
        kept-when-schema-matches writes-ahead-of-a-log search-keeps-no-positions abandoned-repo-keeps-old-facts)
    tarn_test_case(store ${case})
endforeach()
tarn_test_case(store killed-mid-repo WORK ${CMAKE_CURRENT_BINARY_DIR}/work/store/killed)
tarn_test_case(store after-kill-old-facts-remain KEEP_WORK WORK ${CMAKE_CURRENT_BINARY_DIR}/work/store/killed)
set_tests_properties(store/killed-mid-repo PROPERTIES FIXTURES_SETUP killed-store)
set_tests_properties(store/after-kill-old-facts-remain PROPERTIES FIXTURES_REQUIRED killed-store)

set(TARN_ROOTS ${CMAKE_CURRENT_BINARY_DIR}/roots)
if(DEFINED ENV{TMPDIR})
    set(TARN_TEMPORARY $ENV{TMPDIR})
elseif(DEFINED ENV{TEMP})
    set(TARN_TEMPORARY $ENV{TEMP})
else()
    set(TARN_TEMPORARY /tmp)
endif()
file(TO_CMAKE_PATH "${TARN_TEMPORARY}" TARN_TEMPORARY)
string(MD5 TARN_BUILD_DIGEST "${CMAKE_CURRENT_BINARY_DIR}")
string(SUBSTRING "${TARN_BUILD_DIGEST}" 0 12 TARN_BUILD_DIGEST)
set(TARN_OUTSIDE_ROOTS ${TARN_TEMPORARY}/tarn-roots-${TARN_BUILD_DIGEST})
add_test(NAME prepare-roots
    COMMAND ${CMAKE_COMMAND} -DDESTINATION=${TARN_ROOTS} -DOUTSIDE=${TARN_OUTSIDE_ROOTS}
        -P ${CMAKE_CURRENT_SOURCE_DIR}/make_roots.cmake)
set_tests_properties(prepare-roots PROPERTIES FIXTURES_SETUP roots RESOURCE_LOCK roots)

add_executable(layout_test layout_test.c test_assert.c)
target_link_libraries(layout_test PRIVATE tarn_objects)
tarn_strict_warnings(layout_test)
foreach(case IN ITEMS family-is-org sub-org-by-docs-tree sub-org-by-account-name group nested-checkout-skipped
        dot-folder-skipped junction-not-followed root-of-repos no-remote account-differs same-repo-twice
        superproject-is-org foreign-files-unread vendor-folder-vendored root-remembered root-found-walking-up)
    tarn_test_case(layout ${case})
    set_tests_properties(layout/${case} PROPERTIES FIXTURES_REQUIRED roots ENVIRONMENT "TARN_FIXTURE_ROOTS=${TARN_ROOTS};TARN_OUTSIDE_ROOTS=${TARN_OUTSIDE_ROOTS}")
endforeach()

set(TARN_GIT_IDENTITY "GIT_AUTHOR_NAME=tarn-test;GIT_AUTHOR_EMAIL=tarn-test@example.invalid;GIT_COMMITTER_NAME=tarn-test;GIT_COMMITTER_EMAIL=tarn-test@example.invalid")
add_executable(indexer_test indexer_test.c test_assert.c test_git.c)
target_link_libraries(indexer_test PRIVATE tarn_objects)
tarn_strict_warnings(indexer_test)
foreach(case IN ITEMS branch-choice without-a-remote local-commits-ahead branch-local second-run-reads-no-blob
        moved-ref-rereads-one-blob dirty-tree-recorded-not-indexed fetch-runs-git-fetch failed-fetch-is-named
        read-command-reindexes-moved-repo
        vendored-repo-not-indexed identical-blob-stored-once forget-roles-gone file-forget-keeps-shared-content
        unchanged-repo-starts-no-git excluded-file-never-read unborn-head-is-empty fetch-refreshes-fetch-time remote-url-without-userinfo
        vendor-folder-in-a-repo-not-indexed unreadable-blob-skipped-and-counted unreadable-tree-skipped-and-counted
        failed-repo-not-retried-until-its-refs-move)
    tarn_test_case(indexer ${case})
    set_tests_properties(indexer/${case} PROPERTIES ENVIRONMENT "${TARN_GIT_IDENTITY}")
endforeach()

add_executable(written_test written_test.c test_assert.c test_git.c)
target_link_libraries(written_test PRIVATE tarn_objects)
tarn_strict_warnings(written_test)
foreach(case IN ITEMS descent-doc-sections-are-current records-and-archives-are-kinded tasks-yield-state-and-names
        faq-yields-targets-not-sections source-mirror-explains-its-folder purpose-is-the-first-sentence
        org-tree-purpose-and-to-write content-md-is-not-read crlf-bom-and-non-ascii-read-as-plain
        decisions-yield-revision-and-title rules-and-claude-are-current a-traps-file-is-ranked-current-by-the-index
        superseded-record-names-its-replacement
        faq-today-links-are-provenance)
    tarn_test_case(written ${case})
    set_tests_properties(written/${case} PROPERTIES ENVIRONMENT "${TARN_GIT_IDENTITY}")
endforeach()

add_executable(rules_test rules_test.c test_assert.c test_git.c)
target_link_libraries(rules_test PRIVATE tarn_objects)
tarn_strict_warnings(rules_test)
foreach(case IN ITEMS name-gone-refused-in-its-repo name-gone-only-referenced-refused
        name-gone-defined-in-a-c-file-refused unmakeable-index-skips-with-a-reason dead-process-folders-swept
        index-folder-is-private
        ordinary-words-in-backticks-not-flagged name-gone-path-refused
        name-still-in-an-unextracted-file-not-flagged line-written-after-the-name-went-not-flagged
        uncommitted-line-not-flagged shallow-clone-skips-name-gone quick-starts-no-process fenced-code-not-flagged
        each-line-judged-at-its-own-commit name-only-vendored-not-flagged)
    tarn_test_case(rules ${case})
    set_tests_properties(rules/${case} PROPERTIES ENVIRONMENT "${TARN_GIT_IDENTITY}")
endforeach()

add_test(NAME cli/check-never-opens-the-cache-place
    COMMAND ${CMAKE_COMMAND} -DPROGRAM=$<TARGET_FILE:tarn> -DWORK=${CMAKE_CURRENT_BINARY_DIR}/work/cli/cache-place
        -P ${CMAKE_CURRENT_SOURCE_DIR}/expect_check_cache_place.cmake)
set_tests_properties(cli/check-never-opens-the-cache-place PROPERTIES ENVIRONMENT "${TARN_GIT_IDENTITY}")

set(TARN_ANSWER_ROOT ${CMAKE_CURRENT_BINARY_DIR}/answer-root)
set(TARN_ANSWER_CACHE ${CMAKE_CURRENT_BINARY_DIR}/answer-index/cache)
set(TARN_ANSWER_STATE ${CMAKE_CURRENT_BINARY_DIR}/answer-index/state)
add_test(NAME prepare-answer-root
    COMMAND ${CMAKE_COMMAND} -DPROGRAM=$<TARGET_FILE:tarn> -DROOT=${TARN_ANSWER_ROOT} -DCACHE=${TARN_ANSWER_CACHE}
        -DSTATE=${TARN_ANSWER_STATE} -P ${CMAKE_CURRENT_SOURCE_DIR}/make_answer_root.cmake)
set_tests_properties(prepare-answer-root PROPERTIES FIXTURES_SETUP answer-root RESOURCE_LOCK answer-root)

# tarn_expect_answer(<name> <exit code> <working folder under the root, or .> <argument> ...) compares with
# answers/<name>.txt; STDERR compares standard error, FRESH copies the index first, PRE <arguments> runs before.
function(tarn_expect_answer name expected working)
    cmake_parse_arguments(PARSE_ARGV 3 option "STDERR;FRESH" "PRE" "")
    list(JOIN option_UNPARSED_ARGUMENTS "|" arguments)
    set(extra)
    if(option_STDERR)
        list(APPEND extra -DSTREAM=stderr)
    endif()
    if(option_FRESH)
        list(APPEND extra -DFRESH=1 -DPRIVATE=${CMAKE_CURRENT_BINARY_DIR}/answer-private/${name})
    endif()
    if(option_PRE)
        string(REPLACE " " "|" pre "${option_PRE}")
        list(APPEND extra "-DPRE=${pre}")
    endif()
    add_test(NAME answer/${name}
        COMMAND ${CMAKE_COMMAND}
            -DPROGRAM=$<TARGET_FILE:tarn>
            -DROOT=${TARN_ANSWER_ROOT}
            -DINDEX_CACHE=${TARN_ANSWER_CACHE}
            -DINDEX_STATE=${TARN_ANSWER_STATE}
            -DWORKING=${TARN_ANSWER_ROOT}/${working}
            -DARGUMENTS=${arguments}
            -DEXPECTED=${expected}
            -DANSWER=${CMAKE_CURRENT_SOURCE_DIR}/answers/${name}.txt
            ${extra}
            -P ${CMAKE_CURRENT_SOURCE_DIR}/expect_answer.cmake)
    set_tests_properties(answer/${name} PROPERTIES FIXTURES_REQUIRED answer-root RESOURCE_LOCK answer-root)
endfunction()

tarn_expect_answer(map-all 0 . map --all)
tarn_expect_answer(map-scope-from-the-working-folder 0 acme/shared map)
tarn_expect_answer(map-of-a-sub-org-by-its-name 0 . map beta)
tarn_expect_answer(map-json 0 . map --all --json)
tarn_expect_answer(show-org 0 . show acme)
tarn_expect_answer(show-repo 0 . show acme/engine)
tarn_expect_answer(show-folder 0 . show acme/engine/src)
tarn_expect_answer(show-file 0 . show acme/docs/guide/timers.md)
tarn_expect_answer(show-section 0 . show "acme/docs/guide/timers.md#timeouts")
tarn_expect_answer(show-unknown-name 1 . show nothing-here STDERR)
tarn_expect_answer(show-a-name-beyond-the-code-page 1 . show 東京-ü STDERR)
tarn_expect_answer(open-section 0 . open acme/docs/guide/timers.md:6)
tarn_expect_answer(ask-prints-its-reading 0 . ask "how does the host drain the event queue" --all)
tarn_expect_answer(ask-splits-words-at-punctuation-beyond-ascii 0 . ask "how does the host’s event queue drain–in order" --all
    FRESH)
tarn_expect_answer(ask-follows-an-faq-entry 0 . ask "how does the engine keep time without a clock" --all)
tarn_expect_answer(ask-tasks-naming-a-repo 0 . ask "which tasks name the engine" --all)
tarn_expect_answer(ask-files-written-reads-cmake 0 . ask "files written" --all)
tarn_expect_answer(ask-words-without-a-cue-read-sections-and-name-the-shape 0 . ask "which files are we writing to" --all)
tarn_expect_answer(ask-who-calls-a-workflow 0 . ask "who calls merge.yml" --all)
tarn_expect_answer(ask-who-uses-a-symbol 0 . ask "who uses engine_run" --all)
tarn_expect_answer(ask-who-uses-a-prose-word-reads-sections 0 . ask "who uses the run function" --all)
tarn_expect_answer(ask-json 0 . ask "how does the host drain the event queue" --all --json)
tarn_expect_answer(ask-searches-records-below-current 0 . ask "when does the host check each deadline" --all)
tarn_expect_answer(ask-reads-rules-as-current 0 . ask "how is every limit kept" --all)
tarn_expect_answer(ask-ranks-a-superseded-spec-below-its-replacement 0 . ask "how does the tick counter tick" --all)
tarn_expect_answer(ask-follows-no-today-link 0 . ask "where are the limits kept" --all --json)
tarn_expect_answer(ask-cites-the-best-section-of-an-faq-target 0 . ask "how does a timeout fire when the host drains the queue"
    --all)
tarn_expect_answer(ask-files-written-with-tests 0 . ask "files written" --all --tests)
tarn_expect_answer(show-a-queue-repo-lists-its-tasks 0 . show acme/docs)
tarn_expect_answer(query-pins-match-a-computed-expression 0 . query "? pins *place*" --all)
tarn_expect_answer(query-pins-computed-json 0 . query "? pins *place*" --all --json)
tarn_expect_answer(query-unknown-subject 0 . query "? names acme/engine" --all)
tarn_expect_answer(query-chain 0 . query "acme contains* ?" --all)
tarn_expect_answer(query-column-filter 0 . query "? names engine state=open" --all)
tarn_expect_answer(query-glob 0 . query "acme/engine/* links-to ?" --all)
tarn_expect_answer(query-references-names-what-is-not-extracted 0 . query "? references engine_run" --all)
tarn_expect_answer(query-refuses-an-unknown-kind 2 . query "acme contans ?" STDERR)
tarn_expect_answer(query-refuses-a-filter-without-a-value 2 . query "? names engine state" STDERR)
tarn_expect_answer(query-refuses-a-missing-object 2 . query "? names" STDERR)
tarn_expect_answer(gaps-lists-an-unanswered-question 0 . gaps --all FRESH PRE "ask zzqx flibber --all")
tarn_expect_answer(ask-pinned-by-a-repo 0 . ask "who pins acme/engine" --all)
tarn_expect_answer(ask-pinned-by-typed 0 . ask "pinned-by engine" --all --json)
tarn_expect_answer(ask-pins-of-a-repo 0 . ask "what does acme/shared/lib pin" --all)
tarn_expect_answer(query-pins-naming-a-repo 0 . query "? pins acme/engine" --all)
tarn_expect_answer(ask-explains-a-folder 0 . ask "which docs explain acme/engine/src" --all)
tarn_expect_answer(ask-explains-typed 0 . ask "explains acme/engine/src" --all --json)
tarn_expect_answer(query-explains-a-folder 0 . query "? explains acme/engine/src" --all)
tarn_expect_answer(ask-changed-a-repo 0 . ask "changed acme/engine" --all)
tarn_expect_answer(ask-changed-a-file-since-a-day 0 . ask "what changed in acme/engine/src/engine.c since 2026-12-01"
    --all)
tarn_expect_answer(ask-changed-refuses-a-since-it-cannot-read 0 . ask "changed acme/engine since yesterday" --all)
tarn_expect_answer(ask-who-writes-a-path 0 . ask "who writes version.txt" --all)
tarn_expect_answer(ask-who-writes-typed 0 . ask "who-writes generated/version.txt" --all --json)
tarn_expect_answer(ask-a-record-that-matches-clearly-better-outranks-current 0 . ask "how does the flush window batch writes"
    --all)
tarn_expect_answer(ask-cites-the-answering-section-of-a-whole-doc 0 . ask "how is a sink budget watermark chosen" --all)
tarn_expect_answer(ask-a-record-loses-a-tie 0 . ask "what does a lane carry" --all)
tarn_expect_answer(ask-cites-the-section-holding-the-rare-words 0 . ask
    "how does the host queue each event frame with a checksum seal" --all)
tarn_expect_answer(ask-a-shared-name-is-ambiguous 0 . ask "who pins tool" --all)
tarn_expect_answer(ask-a-shared-name-settled-by-its-org 0 . ask "who pins the solo tool" --all)
tarn_expect_answer(ask-what-is-open-for-an-org 0 . ask "tasks acme" --all)
tarn_expect_answer(ask-who-uses-a-token-named-by-its-parts 0 . ask "which repos use the deploy token" --all)
tarn_expect_answer(ask-how-a-secret-is-passed-reads-sections 0 . ask "how does the host pass a secret to a workflow"
    --all)
tarn_expect_answer(ask-how-an-org-drains-its-queue-reads-sections 0 . ask "how does acme drain its event queue" --all)
tarn_expect_answer(ask-who-writes-a-file-nothing-writes-reads-sections 0 . ask "who writes notes.txt" --all)
tarn_expect_answer(ask-cites-a-second-section-for-another-part 0 . ask
    "how does a process reach another process over the relay" --all)
tarn_expect_answer(ask-a-capitalised-part-falls-back-to-the-variable 0 . ask "which repos pass the DEPLOY token" --all)
tarn_expect_answer(ask-what-is-open-for-a-repo-without-a-queue 0 . ask "what is open for acme/engine" --all)
tarn_expect_answer(ask-an-ordinary-word-names-no-repo 0 . ask "what is the tool for" --all)
tarn_expect_answer(ask-an-ordinary-name-with-its-org 0 . ask "what is the solo tool for" --all)
tarn_expect_answer(ask-who-calls-a-prose-word-reads-sections 0 . ask "who calls run for the engine" --all)
tarn_expect_answer(ask-who-uses-a-name-written-as-code 0 . ask "who uses the `run` function" --all)
tarn_expect_answer(ask-a-passing-verb-without-a-secret-reads-sections 0 . ask "who passes the deploy step on" --all)
tarn_expect_answer(ask-what-a-queue-holds 0 . ask "what does the acme queue hold" --all)
tarn_expect_answer(ask-who-passes-a-secret 0 . ask "which repos pass DEPLOY_TOKEN" --all)
tarn_expect_answer(ask-who-reads-a-secret-json 0 . ask "who reads the DEPLOY_TOKEN secret" --all --json)

add_test(NAME answer/stale-remote-ref-and-fetch
    COMMAND ${CMAKE_COMMAND} -DPROGRAM=$<TARGET_FILE:tarn> -DWORK=${CMAKE_CURRENT_BINARY_DIR}/work/answer/stale-ref
        -P ${CMAKE_CURRENT_SOURCE_DIR}/expect_stale_ref.cmake)
set_tests_properties(answer/stale-remote-ref-and-fetch PROPERTIES ENVIRONMENT "${TARN_GIT_IDENTITY}")

add_test(NAME answer/tree-rules
    COMMAND ${CMAKE_COMMAND} -DPROGRAM=$<TARGET_FILE:tarn> -DWORK=${CMAKE_CURRENT_BINARY_DIR}/work/answer/tree-rules
        -P ${CMAKE_CURRENT_SOURCE_DIR}/expect_tree_rules.cmake)

add_executable(rank_test rank_test.c test_assert.c)
target_link_libraries(rank_test PRIVATE tarn_objects)
tarn_strict_warnings(rank_test)
foreach(case IN ITEMS faq-matches-at-sixty-percent faq-needs-sixty-percent faq-needs-two-words
        faq-reads-a-plural-as-its-singular faq-does-not-pair-use-with-user)
    tarn_test_case(rank ${case})
endforeach()

add_executable(answer_test answer_test.c test_assert.c)
target_link_libraries(answer_test PRIVATE tarn_objects)
tarn_strict_warnings(answer_test)
foreach(case IN ITEMS json-replaces-invalid-utf8 json-keeps-valid-utf8)
    tarn_test_case(answer ${case})
endforeach()

add_executable(generate_test generate_test.c test_snapshot.c)
target_link_libraries(generate_test PRIVATE tarn_objects)
tarn_strict_warnings(generate_test)

set(TARN_WRITE_TREES ${CMAKE_CURRENT_BINARY_DIR}/write-trees)
add_test(NAME prepare-write-trees
    COMMAND ${CMAKE_COMMAND}
        -DSOURCE=${CMAKE_CURRENT_SOURCE_DIR}/write-trees
        -DDESTINATION=${TARN_WRITE_TREES}
        -P ${CMAKE_CURRENT_SOURCE_DIR}/prepare_trees.cmake)
set_tests_properties(prepare-write-trees PROPERTIES FIXTURES_SETUP write-trees)

file(GLOB TARN_WRITE_CASES LIST_DIRECTORIES true CONFIGURE_DEPENDS RELATIVE ${CMAKE_CURRENT_SOURCE_DIR}/write-trees
    ${CMAKE_CURRENT_SOURCE_DIR}/write-trees/*)
foreach(case IN LISTS TARN_WRITE_CASES)
    add_test(NAME generate/${case} COMMAND generate_test ${TARN_WRITE_TREES} ${case} ${TARN_SNAPSHOTS})
    set_tests_properties(generate/${case} PROPERTIES FIXTURES_REQUIRED write-trees RESOURCE_LOCK write-trees)
endforeach()

function(tarn_expect_exit name expected)
    list(JOIN ARGN "|" arguments)
    add_test(NAME cli/${name}
        COMMAND ${CMAKE_COMMAND}
            -DPROGRAM=$<TARGET_FILE:tarn>
            -DARGUMENTS=${arguments}
            -DEXPECTED=${expected}
            -P ${CMAKE_CURRENT_SOURCE_DIR}/expect_exit.cmake)
    set_tests_properties(cli/${name} PROPERTIES FIXTURES_REQUIRED trees)
endfunction()

tarn_expect_exit(passes-a-clean-tree 0 check ${TARN_TREES}/anchor-link)
tarn_expect_exit(refuses-a-broken-tree 1 check ${TARN_TREES}/missing-readme)
tarn_expect_exit(refuses-an-unknown-option 2 check --no-such-option)
tarn_expect_exit(refuses-a-missing-root 2 check ${TARN_TREES}/no-such-tree)
tarn_expect_exit(no-command 2)
tarn_expect_exit(unknown-command 2 no-such-command)
tarn_expect_exit(refuses-a-public-tree-naming-a-private-repo 1 check
    --snapshot ${TARN_SNAPSHOTS}/intisy.snapshot --repository intisy/public ${TARN_TREES}/boundary-public-names-private)
tarn_expect_exit(reads-a-crlf-snapshot-with-a-bom 0 check
    --snapshot ${TARN_SNAPSHOTS}/crlf-bom.snapshot --repository intisy/tarn ${TARN_TREES}/anchor-link)
tarn_expect_exit(refuses-a-snapshot-without-a-repository 2 check
    --snapshot ${TARN_SNAPSHOTS}/intisy.snapshot ${TARN_TREES}/anchor-link)
tarn_expect_exit(refuses-a-repository-without-a-snapshot 2 check --repository intisy/tarn ${TARN_TREES}/anchor-link)
tarn_expect_exit(refuses-a-repository-the-snapshot-lacks 2 check
    --snapshot ${TARN_SNAPSHOTS}/intisy.snapshot --repository intisy/nobody ${TARN_TREES}/anchor-link)
tarn_expect_exit(refuses-a-malformed-snapshot 2 check
    --snapshot ${TARN_SNAPSHOTS}/malformed.snapshot --repository intisy/tarn ${TARN_TREES}/anchor-link)
tarn_expect_exit(refuses-a-snapshot-with-a-blank-line 2 check
    --snapshot ${TARN_SNAPSHOTS}/blank-line.snapshot --repository intisy/tarn ${TARN_TREES}/anchor-link)
tarn_expect_exit(refuses-a-snapshot-with-a-trailing-space 2 check
    --snapshot ${TARN_SNAPSHOTS}/trailing-space.snapshot --repository intisy/tarn ${TARN_TREES}/anchor-link)
tarn_expect_exit(refuses-a-snapshot-with-a-tab 2 check
    --snapshot ${TARN_SNAPSHOTS}/tab.snapshot --repository intisy/tarn ${TARN_TREES}/anchor-link)
tarn_expect_exit(refuses-a-snapshot-with-a-missing-word 2 check
    --snapshot ${TARN_SNAPSHOTS}/missing-word.snapshot --repository intisy/tarn ${TARN_TREES}/anchor-link)
tarn_expect_exit(refuses-a-snapshot-with-an-extra-word 2 check
    --snapshot ${TARN_SNAPSHOTS}/extra-word.snapshot --repository intisy/tarn ${TARN_TREES}/anchor-link)
tarn_expect_exit(refuses-a-snapshot-with-an-empty-purpose 2 check
    --snapshot ${TARN_SNAPSHOTS}/empty-purpose.snapshot --repository intisy/tarn ${TARN_TREES}/anchor-link)
tarn_expect_exit(refuses-a-snapshot-listing-a-repo-twice 2 check
    --snapshot ${TARN_SNAPSHOTS}/duplicate.snapshot --repository intisy/tarn ${TARN_TREES}/anchor-link)
tarn_expect_exit(refuses-a-missing-snapshot 2 check
    --snapshot ${TARN_SNAPSHOTS}/no-such.snapshot --repository intisy/tarn ${TARN_TREES}/anchor-link)

add_test(NAME cli/write
    COMMAND ${CMAKE_COMMAND}
        -DPROGRAM=$<TARGET_FILE:tarn>
        -DTREE=${TARN_WRITE_TREES}/write-source-children
        -DWORKING=${CMAKE_CURRENT_BINARY_DIR}/cli-write
        -DFILE=docs/source/src/README.md
        -P ${CMAKE_CURRENT_SOURCE_DIR}/expect_write.cmake)
set_tests_properties(cli/write PROPERTIES FIXTURES_REQUIRED write-trees RESOURCE_LOCK write-trees)

add_test(NAME self
    COMMAND tarn check --snapshot ${TARN_SNAPSHOTS}/self.snapshot --repository intisy/tarn ${PROJECT_SOURCE_DIR})

add_test(NAME cli/warn-only-prints-every-finding-and-exits-zero
    COMMAND ${CMAKE_COMMAND}
        -DPROGRAM=$<TARGET_FILE:tarn>
        -DARGUMENTS=check|--warn-only|${TARN_TREES}/missing-readme
        -DEXPECTED=0
        "-DHAS=^refused docs/guide:0 missing-readme "
        "-DHAS_ALSO=warned \\.:0 org-unlisted "
        -P ${CMAKE_CURRENT_SOURCE_DIR}/expect_exit.cmake)
set_tests_properties(cli/warn-only-prints-every-finding-and-exits-zero PROPERTIES FIXTURES_REQUIRED trees)

set(TARN_STUB_GIT_FOLDER ${CMAKE_CURRENT_BINARY_DIR}/stub-git)
add_executable(stub_git stub_git.c)
set_target_properties(stub_git PROPERTIES OUTPUT_NAME git RUNTIME_OUTPUT_DIRECTORY $<1:${TARN_STUB_GIT_FOLDER}>)
tarn_strict_warnings(stub_git)
file(TO_NATIVE_PATH ${TARN_STUB_GIT_FOLDER} TARN_STUB_GIT_PATH)
set_tests_properties(check/source-doc-stale check/source-doc-shallow PROPERTIES ENVIRONMENT "PATH=${TARN_STUB_GIT_PATH}")

if(CMAKE_HOST_WIN32)
    file(TO_NATIVE_PATH ${TARN_TREES}/source-doc-stale TARN_STALE_TREE)
    set(TARN_STALE_TREE "${TARN_STALE_TREE}\\")
else()
    set(TARN_STALE_TREE "${TARN_TREES}/source-doc-stale/")
endif()
add_test(NAME cli/staleness-trims-a-trailing-separator
    COMMAND ${CMAKE_COMMAND}
        -DPROGRAM=$<TARGET_FILE:tarn>
        -DARGUMENTS=check|${TARN_STALE_TREE}
        -DEXPECTED=0
        "-DHAS=warned docs/source/src:0 source-doc-stale src has commits 20 days"
        -P ${CMAKE_CURRENT_SOURCE_DIR}/expect_exit.cmake)
set_tests_properties(cli/staleness-trims-a-trailing-separator PROPERTIES
    FIXTURES_REQUIRED trees ENVIRONMENT "PATH=${TARN_STUB_GIT_PATH}")

function(tarn_expect_git_calls name calls tree)
    set(git_log ${CMAKE_CURRENT_BINARY_DIR}/${name}.git-log)
    add_test(NAME cli/${name}
        COMMAND ${CMAKE_COMMAND}
            -DPROGRAM=$<TARGET_FILE:tarn>
            "-DARGUMENTS=check|${ARGN}|${TARN_TREES}/${tree}"
            -DEXPECTED=0
            -DGIT_LOG=${git_log}
            -DGIT_CALLS=${calls}
            -P ${CMAKE_CURRENT_SOURCE_DIR}/expect_exit.cmake)
    set_tests_properties(cli/${name} PROPERTIES
        FIXTURES_REQUIRED trees ENVIRONMENT "PATH=${TARN_STUB_GIT_PATH};TARN_STUB_GIT_LOG=${git_log}")
endfunction()

tarn_expect_git_calls(quick-makes-no-git-call-on-a-stale-tree none source-doc-stale --quick)
tarn_expect_git_calls(quick-makes-no-git-call-on-a-shallow-tree none source-doc-shallow --quick)
tarn_expect_git_calls(without-quick-the-stub-sees-git-calls some source-doc-stale --warn-only)

add_executable(adopt_test adopt_test.c test_snapshot.c)
target_link_libraries(adopt_test PRIVATE tarn_objects)
tarn_strict_warnings(adopt_test)

set(TARN_ADOPT_TREES ${CMAKE_CURRENT_BINARY_DIR}/adopt-trees)
add_test(NAME prepare-adopt-trees
    COMMAND ${CMAKE_COMMAND}
        -DSOURCE=${CMAKE_CURRENT_SOURCE_DIR}/adopt-trees
        -DDESTINATION=${TARN_ADOPT_TREES}
        -P ${CMAKE_CURRENT_SOURCE_DIR}/prepare_trees.cmake)
set_tests_properties(prepare-adopt-trees PROPERTIES FIXTURES_SETUP adopt-trees RESOURCE_LOCK adopt-trees)

file(GLOB TARN_ADOPT_CASES LIST_DIRECTORIES true CONFIGURE_DEPENDS RELATIVE ${CMAKE_CURRENT_SOURCE_DIR}/adopt-trees
    ${CMAKE_CURRENT_SOURCE_DIR}/adopt-trees/*)
foreach(case IN LISTS TARN_ADOPT_CASES)
    add_test(NAME adopt/${case} COMMAND adopt_test ${TARN_ADOPT_TREES} ${case} ${TARN_SNAPSHOTS})
    set_tests_properties(adopt/${case} PROPERTIES FIXTURES_REQUIRED adopt-trees RESOURCE_LOCK adopt-trees)
endforeach()

set(TARN_STANDARD_REF 0123456789abcdef0123456789abcdef01234567)
tarn_expect_exit(adopt-refuses-a-missing-standard-ref 2 adopt repo ${TARN_TREES}/anchor-link)
tarn_expect_exit(adopt-refuses-a-short-standard-ref 2 adopt repo --standard-ref 0123abc ${TARN_TREES}/anchor-link)
tarn_expect_exit(adopt-refuses-an-unknown-kind 2 adopt site --standard-ref ${TARN_STANDARD_REF} ${TARN_TREES}/anchor-link)
tarn_expect_exit(adopt-refuses-a-check-option 2
    adopt repo --standard-ref ${TARN_STANDARD_REF} --warn-only ${TARN_TREES}/anchor-link)
tarn_expect_exit(adopt-refuses-a-missing-root 2 adopt repo --standard-ref ${TARN_STANDARD_REF} ${TARN_TREES}/no-such-tree)
add_test(NAME cli/adopt-org-without-naula-leaves-the-block-empty
    COMMAND ${CMAKE_COMMAND} -DPROGRAM=$<TARGET_FILE:tarn>
        "-DARGUMENTS=adopt|org|--standard-ref|${TARN_STANDARD_REF}|${TARN_TREES}/org-tree" -DEXPECTED=0
        "-DHAS=org-unlisted: the org-repos block is left empty" -P ${CMAKE_CURRENT_SOURCE_DIR}/expect_exit.cmake)
set_tests_properties(cli/adopt-org-without-naula-leaves-the-block-empty PROPERTIES FIXTURES_REQUIRED trees)
tarn_expect_exit(adopt-org-refuses-a-repository-the-snapshot-lacks 2
    adopt org --standard-ref ${TARN_STANDARD_REF} --snapshot ${TARN_SNAPSHOTS}/intisy.snapshot --repository intisy/nobody
    ${TARN_TREES}/org-tree)
tarn_expect_exit(adopt-repo-refuses-a-snapshot 2
    adopt repo --standard-ref ${TARN_STANDARD_REF} --snapshot ${TARN_SNAPSHOTS}/intisy.snapshot --repository intisy/tarn
    ${TARN_TREES}/anchor-link)
tarn_expect_exit(adopt-org-refuses-a-repo-docs-tree 1
    adopt org --standard-ref ${TARN_STANDARD_REF} --snapshot ${TARN_SNAPSHOTS}/intisy.snapshot --repository intisy/docs
    ${TARN_TREES}/anchor-link)
tarn_expect_exit(adopt-repo-refuses-an-org-docs-tree 1 adopt repo --standard-ref ${TARN_STANDARD_REF} ${TARN_TREES}/org-tree)

add_test(NAME cli/adopt-plans-without-writing
    COMMAND ${CMAKE_COMMAND}
        -DPROGRAM=$<TARGET_FILE:tarn>
        -DARGUMENTS=adopt|repo|--standard-ref|${TARN_STANDARD_REF}|${TARN_TREES}/anchor-link
        -DEXPECTED=0
        "-DHAS=^keep docs/VERSION\nkeep docs/README\\.md\nkeep docs/core/README\\.md\ncreate \\.github/workflows/docs\\.yml\n$"
        -P ${CMAKE_CURRENT_SOURCE_DIR}/expect_exit.cmake)
set_tests_properties(cli/adopt-plans-without-writing PROPERTIES FIXTURES_REQUIRED trees)

add_test(NAME cli/adopt-writes
    COMMAND ${CMAKE_COMMAND}
        -DPROGRAM=$<TARGET_FILE:tarn>
        -DSOURCE=${CMAKE_CURRENT_SOURCE_DIR}/adopt-trees/adopt-repo
        -DPREPARE=${CMAKE_CURRENT_SOURCE_DIR}/prepare_trees.cmake
        -DWORKING=${CMAKE_CURRENT_BINARY_DIR}/cli-adopt
        -DSTANDARD_REF=${TARN_STANDARD_REF}
        -P ${CMAKE_CURRENT_SOURCE_DIR}/expect_adopt.cmake)

function(tarn_expect_adopt_refusal name)
    list(JOIN ARGN "|" arguments)
    add_test(NAME cli/${name}
        COMMAND ${CMAKE_COMMAND}
            -DPROGRAM=$<TARGET_FILE:tarn>
            -DARGUMENTS=${arguments}
            -DEXPECTED=1
            -P ${CMAKE_CURRENT_SOURCE_DIR}/expect_exit.cmake)
    set_tests_properties(cli/${name} PROPERTIES FIXTURES_REQUIRED adopt-trees RESOURCE_LOCK adopt-trees)
endfunction()

tarn_expect_adopt_refusal(adopt-org-refuses-a-foreign-version
    adopt org --standard-ref ${TARN_STANDARD_REF} --snapshot ${TARN_SNAPSHOTS}/intisy.snapshot --repository intisy/docs
    ${TARN_ADOPT_TREES}/adopt-refuses-foreign-version)
tarn_expect_adopt_refusal(adopt-org-refuses-a-public-repo-holding-records
    adopt org --standard-ref ${TARN_STANDARD_REF} --snapshot ${TARN_SNAPSHOTS}/intisy.snapshot --repository intisy/public
    ${TARN_ADOPT_TREES}/adopt-refuses-public-records)
tarn_expect_adopt_refusal(adopt-repo-refuses-a-case-differing-folder
    adopt repo --standard-ref ${TARN_STANDARD_REF} ${TARN_ADOPT_TREES}/adopt-refuses-case-differing-folder)
tarn_expect_adopt_refusal(adopt-repo-refuses-an-unwritable-folder
    adopt repo --standard-ref ${TARN_STANDARD_REF} --write ${TARN_ADOPT_TREES}/adopt-refuses-unwritable)

if(CMAKE_HOST_WIN32)
    find_program(TARN_GIT git)
    set(TARN_GIT_BASH_HINTS "C:/Program Files/Git/bin" "C:/Program Files/Git/usr/bin")
    if(TARN_GIT)
        get_filename_component(TARN_GIT_FOLDER ${TARN_GIT} DIRECTORY)
        list(PREPEND TARN_GIT_BASH_HINTS ${TARN_GIT_FOLDER}/../bin ${TARN_GIT_FOLDER}/../usr/bin)
    endif()
    find_program(TARN_BASH bash HINTS ${TARN_GIT_BASH_HINTS} NO_DEFAULT_PATH)
    if(NOT TARN_BASH)
        message(FATAL_ERROR "the hook tests need Git Bash, not the WSL launcher in System32, and it was found neither beside git nor under C:/Program Files/Git; pass -DTARN_BASH=<path to bash.exe>")
    endif()
else()
    find_program(TARN_BASH bash)
endif()

function(tarn_expect_hook name tree expected_lines)
    add_test(NAME hook/${name}
        COMMAND ${CMAKE_COMMAND}
            -DBASH=${TARN_BASH}
            -DHOOK=${PROJECT_SOURCE_DIR}/hook/session-start.sh
            -DPROGRAM=$<TARGET_FILE:tarn>
            -DTREE=${CMAKE_CURRENT_SOURCE_DIR}/hook-trees/${tree}
            -DEXPECTED_LINES=${expected_lines}
            ${ARGN}
            -P ${CMAKE_CURRENT_SOURCE_DIR}/expect_hook.cmake)
    set_tests_properties(hook/${name} PROPERTIES TIMEOUT 180)
endfunction()

if(TARN_BASH)
    tarn_expect_hook(prints-the-refusal missing-readme 1 "-DHAS=^refused docs/guide:0 missing-readme ")
    tarn_expect_hook(finds-a-repo-tree-from-a-subfolder missing-readme 1 -DSTART=docs/guide
        "-DHAS=^refused docs/guide:0 missing-readme ")
    tarn_expect_hook(finds-an-org-tree-from-a-subfolder org-tree 1 -DSTART=guide
        "-DHAS=^refused guide:0 missing-readme ")
    tarn_expect_hook(prints-nothing-for-a-clean-tree clean 0)
    tarn_expect_hook(prints-nothing-in-a-family-beside-its-docs-repo family 0 -DSTART=core/src)
    tarn_expect_hook(prints-nothing-for-a-version-that-is-not-strict loose-version 0 -DSTART=guide)
    tarn_expect_hook(prints-nothing-without-the-standard no-standard 0)
    tarn_expect_hook(cuts-at-twenty-lines many-findings 21 -DUNLISTED=25 "-DHAS=^tarn: 5 more lines")
    tarn_expect_hook(says-how-to-build-a-missing-program missing-readme 1
        -DPROGRAM=${CMAKE_CURRENT_BINARY_DIR}/no-such-program "-DHAS=build it from intisy/tarn")
    tarn_expect_hook(says-how-to-build-a-program-that-is-not-executable missing-readme 1
        -DPROGRAM=${CMAKE_CURRENT_SOURCE_DIR}/hook-trees/no-standard/README.md "-DHAS=build it from intisy/tarn")
    tarn_expect_hook(finds-a-tree-from-a-forward-slash-path missing-readme 1 -DSTART=docs/guide
        -DWALK_FROM=<working>/docs/guide "-DHAS=^refused docs/guide:0 missing-readme ")
    tarn_expect_hook(walk-stops-at-a-drive-letter no-standard 0 -DWALK_FROM=C:/no-such-tarn-folder/deeper)
    tarn_expect_hook(walk-stops-at-a-bare-drive no-standard 0 -DWALK_FROM=C:)
    tarn_expect_hook(walk-stops-at-a-drive-root no-standard 0 -DWALK_FROM=C:/)
    tarn_expect_hook(walk-stops-at-a-unc-share no-standard 0 -DWALK_FROM=//no-such-tarn-host.invalid/share/deeper)
    tarn_expect_hook(walk-stops-at-the-root no-standard 0 -DWALK_FROM=/)
    tarn_expect_hook(walk-stops-with-a-trailing-slash no-standard 0 -DWALK_FROM=/no-such-tarn-folder/deeper/)
    tarn_expect_hook(walk-stops-on-a-relative-path no-standard 0 -DWALK_FROM=no-such-tarn-folder/deeper)
    tarn_expect_hook(indexes-the-working-repo-quietly no-standard 0 -DINDEXED=1)
    set_tests_properties(hook/indexes-the-working-repo-quietly PROPERTIES RUN_SERIAL TRUE)
    tarn_expect_hook(prints-nothing-without-tarn-outside-a-tree no-standard 0
        -DPROGRAM=${CMAKE_CURRENT_BINARY_DIR}/no-such-program)
    tarn_expect_hook(stops-an-index-past-five-seconds no-standard 0
        -DPROGRAM=${CMAKE_CURRENT_SOURCE_DIR}/stub-tarn/tarn -DMAX_SECONDS=15)
else()
    message(WARNING "bash was not found, so the hook tests are not registered")
endif()

add_executable(kinds_test kinds_test.c test_assert.c)
target_link_libraries(kinds_test PRIVATE tarn_objects)
tarn_strict_warnings(kinds_test)
foreach(case IN ITEMS postings-interned-and-keyed-by-name implied-extractor-not-stored unknown-kind-refused
        kind-refused-from-an-extractor-it-does-not-name unread-counted-per-source
        every-kind-has-its-extractor fact-tables-keyed-by-content)
    tarn_test_case(kinds ${case})
endforeach()

if(CMAKE_CONFIGURATION_TYPES)
    set(TARN_KIND_CONFIG $<CONFIG>)
else()
    set(TARN_KIND_CONFIG ${CMAKE_BUILD_TYPE})
endif()
add_test(NAME kinds/a-kind-is-one-file-and-one-line
    COMMAND ${CMAKE_COMMAND}
        -DSOURCE=${PROJECT_SOURCE_DIR}
        -DFIXTURE=${CMAKE_CURRENT_SOURCE_DIR}/kinds/fixture.c
        -DWORK=${TARN_TEMPORARY}/tarn-kind-${TARN_BUILD_DIGEST}
        -DGENERATOR=${CMAKE_GENERATOR}
        -DCONFIG=${TARN_KIND_CONFIG}
        -DC_COMPILER=${CMAKE_C_COMPILER}
        -DC_FLAGS=${CMAKE_C_FLAGS}
        -DLINKER_FLAGS=${CMAKE_EXE_LINKER_FLAGS}
        -P ${CMAKE_CURRENT_SOURCE_DIR}/expect_kind_added.cmake)
set_tests_properties(kinds/a-kind-is-one-file-and-one-line PROPERTIES ENVIRONMENT "${TARN_GIT_IDENTITY}" TIMEOUT 1200)

add_executable(lexer_test lexer_test.c test_assert.c)
target_link_libraries(lexer_test PRIVATE tarn_objects)
tarn_strict_warnings(lexer_test)
foreach(case IN ITEMS c-comments-and-strings shell-comments-and-quotes cmake-arguments-brackets-and-comments
        crlf-and-bom-count-lines-as-lf template-literal-is-one-string jsx-text-is-skipped shell-heredoc-is-skipped
        triple-quotes-run-over-lines declarations-keep-comments-and-directives)
    tarn_test_case(lexer ${case})
endforeach()

add_executable(extract_test extract_test.c test_assert.c test_git.c)
target_link_libraries(extract_test PRIVATE tarn_objects)
tarn_strict_warnings(extract_test)
foreach(case IN ITEMS workflow-uses-with-ref-and-inputs workflow-env-keys cmake-sibling-is-a-pin-without-commit
        cmake-sibling-answers-per-branch cmake-sibling-rereads-when-the-folder-appears cmake-computed-path-is-a-computed-pin
        cmake-fetchcontent-with-commit submodule-with-its-gitlink-commit moved-gitlink-rereads-the-pin
        cmake-file-writes-exact-and-computed package-json-git-dependencies vendored-files-not-extracted
        crlf-bom-and-non-ascii-extract-as-plain unread-constructs-counted identifiers-skip-comments-and-strings
        identifiers-only-from-languages-read-by-their-rules identifiers-posted-once-per-file vendored-code-never-posted
        changed-file-forgets-its-old-facts workflow-block-scalar-body-not-read workflow-bom-before-the-first-key
        cmake-variable-set-once-resolves cmake-function-hands-back-a-variable cmake-parameter-read-at-each-call
        cmake-unsure-variable-stays-computed identifiers-inside-generator-expressions workflow-secrets-and-with-names
        every-code-extension-extracted-or-listed cmake-configure-and-copy-write)
    tarn_test_case(extract ${case})
    set_tests_properties(extract/${case} PROPERTIES ENVIRONMENT "${TARN_GIT_IDENTITY}")
endforeach()

add_executable(stub_program stub_program.c)
set_target_properties(stub_program PROPERTIES OUTPUT_NAME tarn-stub RUNTIME_OUTPUT_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/stub-program)
tarn_strict_warnings(stub_program)

add_executable(stub_naula stub_naula.c)
set_target_properties(stub_naula PROPERTIES OUTPUT_NAME naula RUNTIME_OUTPUT_DIRECTORY $<1:${CMAKE_CURRENT_BINARY_DIR}/stub-naula>)
tarn_strict_warnings(stub_naula)
add_test(NAME check/org-listing-comes-from-naula
    COMMAND ${CMAKE_COMMAND} -DPROGRAM=$<TARGET_FILE:tarn> -DSTUB=$<TARGET_FILE_DIR:stub_naula>
        -DTREE=${TARN_TREES}/boundary-public-names-private -DWORK=${CMAKE_CURRENT_BINARY_DIR}/work/org-listing
        -P ${CMAKE_CURRENT_SOURCE_DIR}/expect_org_listing.cmake)
set_tests_properties(check/org-listing-comes-from-naula PROPERTIES FIXTURES_REQUIRED trees)
add_test(NAME check/rules-budget-follows-the-orgs-parent
    COMMAND ${CMAKE_COMMAND} -DPROGRAM=$<TARGET_FILE:tarn> -DSTUB=$<TARGET_FILE_DIR:stub_naula>
        -DTREE=${TARN_TREES}/rules-between-budgets -DWORK=${CMAKE_CURRENT_BINARY_DIR}/work/rules-budget
        -P ${CMAKE_CURRENT_SOURCE_DIR}/expect_rules_budget.cmake)
set_tests_properties(check/rules-budget-follows-the-orgs-parent PROPERTIES FIXTURES_REQUIRED trees)
add_test(NAME index/org-listing-comes-from-naula
    COMMAND ${CMAKE_COMMAND} -DPROGRAM=$<TARGET_FILE:tarn> -DSTUB=$<TARGET_FILE_DIR:stub_naula>
        -DWORK=${CMAKE_CURRENT_BINARY_DIR}/work/index-listing -P ${CMAKE_CURRENT_SOURCE_DIR}/expect_index_listing.cmake)
set_tests_properties(index/org-listing-comes-from-naula PROPERTIES TIMEOUT 300)
add_test(NAME check/link-asked-of-its-host-anonymously
    COMMAND ${CMAKE_COMMAND} -DPROGRAM=$<TARGET_FILE:tarn> -DTREE=${TARN_TREES}/anchor-link
        -DWORK=${CMAKE_CURRENT_BINARY_DIR}/work/probe -P ${CMAKE_CURRENT_SOURCE_DIR}/expect_probe.cmake)
set_tests_properties(check/link-asked-of-its-host-anonymously PROPERTIES FIXTURES_REQUIRED trees)

add_test(NAME index/unreadable-object-marked
    COMMAND ${CMAKE_COMMAND} -DPROGRAM=$<TARGET_FILE:tarn> -DWORK=${CMAKE_CURRENT_BINARY_DIR}/work/index/unreadable
        -P ${CMAKE_CURRENT_SOURCE_DIR}/expect_unreadable.cmake)

add_executable(process_test process_test.c test_assert.c)
target_link_libraries(process_test PRIVATE tarn_objects)
tarn_strict_warnings(process_test)
foreach(case IN ITEMS working-folder-never-searched relative-path-entry-never-searched
        absolute-entry-after-them-is-searched pathext-honoured batch-file-refuses-what-cmd-would-expand
        bounded-kills-at-its-timeout bounded-replaces-and-removes-variables bounded-collects-standard-error)
    tarn_test_case(process ${case})
    set_tests_properties(process/${case} PROPERTIES ENVIRONMENT "TARN_STUB_PROGRAM=$<TARGET_FILE:stub_program>")
endforeach()

add_test(NAME cli/check-never-runs-git-from-the-working-folder
    COMMAND ${CMAKE_COMMAND} -DPROGRAM=$<TARGET_FILE:tarn> -DSTUB=$<TARGET_FILE:stub_git>
        -DTREE=${TARN_TREES}/source-doc-stale -DWORK=${CMAKE_CURRENT_BINARY_DIR}/work/cli/git-not-from-working-folder
        -P ${CMAKE_CURRENT_SOURCE_DIR}/expect_git_not_from_working_folder.cmake)
set_tests_properties(cli/check-never-runs-git-from-the-working-folder PROPERTIES FIXTURES_REQUIRED trees)

add_executable(access_test access_test.c test_assert.c test_git.c)
target_link_libraries(access_test PRIVATE tarn_objects)
tarn_strict_warnings(access_test)
foreach(case IN ITEMS unreadable-file-refused unreadable-folder-refused unwritable-file-refused)
    tarn_test_case(access ${case})
endforeach()

add_executable(reference_test reference_test.c test_assert.c)
target_link_libraries(reference_test PRIVATE tarn_objects)
tarn_strict_warnings(reference_test)
foreach(case IN ITEMS every-kind-in-the-headers-order declarators-as-c-writes-them structs-inside-structs
        names-only-a-macro-makes-are-not-shown conditions-are-shown-and-never-decided
        every-form-of-an-item-stands-in-one-block the-overview-lists-every-item-in-its-group
        the-overview-keeps-one-line-for-each-item
        a-labelled-line-after-the-result-stands-alone two-readings-that-fit-are-not-shown
        one-reading-that-fits-is-shown the-two-shapes-that-are-read-wrong a-page-is-exact
        the-check-refuses-each-fault-at-its-line one-comment-serves-every-declaration-of-a-name
        a-trailing-comment-belongs-to-what-stands-before broken-headers-are-refused-with-their-place
        limits-refuse-what-is-past-them a-page-past-its-limit-is-refused names-in-a-comment-become-links
        comments-keep-their-blocks comments-open-nothing-of-their-own code-spans-hold-any-backticks
        words-are-split-outside-code pages-have-steady-addresses
        a-surface-is-written-with-links-between-its-pages line-ends-do-not-change-a-page
        a-broken-header-writes-nothing settings-are-not-trusted nothing-is-left-out-in-silence
        a-trailing-comment-belongs-to-the-last-name-at-its-depth
        no-comment-crosses-a-line-of-the-preprocessor a-comment-that-says-nothing-is-none
        one-unreadable-declaration-leaves-the-others no-link-is-read-through settings-behind-a-link-are-not-read
        nothing-is-written-through-a-link a-page-replaces-the-one-of-before two-files-never-make-one-page
        hostile-headers-stay-within-their-steps what-takes-too-many-steps-is-refused-at-its-place
        a-surface-has-limits-as-a-whole
        marks-of-code-become-code bytes-that-are-not-utf8-cost-one-comment marks-that-mislead-a-reader-are-spaces
        a-comment-is-parsed-once-for-its-names findings-after-code-keep-their-line
        rare-shapes-are-read-as-c-reads-them rare-comments-keep-their-meaning a-link-prefers-the-page-it-stands-on
        settings-past-their-limit-are-refused another-language-fits-the-model only-the-guard-is-taken-for-one)
    tarn_test_case(reference ${case})
endforeach()

add_executable(reference_fuzz_test reference_fuzz_test.c test_assert.c)
target_link_libraries(reference_fuzz_test PRIVATE tarn_objects)
tarn_strict_warnings(reference_fuzz_test)
if(CMAKE_C_FLAGS MATCHES "-fsanitize")
    set(TARN_FUZZ_SECONDS 300)
else()
    set(TARN_FUZZ_SECONDS 0)
endif()
add_test(NAME reference/fuzz COMMAND reference_fuzz_test 20000 ${TARN_FUZZ_SECONDS})
set_tests_properties(reference/fuzz PROPERTIES TIMEOUT 1200)
add_test(NAME cli/build-writes-and-checks-a-reference
    COMMAND ${CMAKE_COMMAND}
        -DPROGRAM=$<TARGET_FILE:tarn>
        -DWORK=${CMAKE_CURRENT_BINARY_DIR}/work/build
        -P ${CMAKE_CURRENT_SOURCE_DIR}/expect_build.cmake)
