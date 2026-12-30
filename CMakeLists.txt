cmake_minimum_required(VERSION 3.15)
project(tarn C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

function(tarn_strict_warnings target)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /WX /utf-8)
        target_compile_definitions(${target} PRIVATE _CRT_SECURE_NO_WARNINGS)
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
endfunction()

add_library(tarn_sqlite STATIC vendor/sqlite/sqlite3.c)
target_include_directories(tarn_sqlite SYSTEM PUBLIC vendor/sqlite)
target_compile_definitions(tarn_sqlite PRIVATE SQLITE_ENABLE_FTS5 SQLITE_THREADSAFE=0 SQLITE_OMIT_LOAD_EXTENSION)
if(NOT WIN32)
    target_link_libraries(tarn_sqlite PUBLIC m)
endif()

add_library(tarn_cjson STATIC vendor/cjson/cJSON.c)
target_include_directories(tarn_cjson SYSTEM PUBLIC vendor/cjson)
if(NOT WIN32)
    target_link_libraries(tarn_cjson PUBLIC m)
endif()

include(cmake/kinds.cmake)

add_library(tarn_objects OBJECT
    ${TARN_EXTRACTOR_SOURCES}
    ${TARN_GENERATED_FOLDER}/extractor_registry.c
    src/adopt.c
    src/answer.c
    src/boundary.c
    src/branches.c
    src/check.c
    src/check_index.c
    src/command.c
    src/command_adopt.c
    src/command_ask.c
    src/command_build.c
    src/command_check.c
    src/command_gaps.c
    src/command_index.c
    src/command_map.c
    src/command_open.c
    src/command_query.c
    src/command_show.c
    src/config.c
    src/directory.c
    src/doc_code.c
    src/doc_comment.c
    src/doc_words.c
    src/drift.c
    src/emit.c
    src/extract_helpers.c
    src/freshen.c
    src/generate.c
    src/git_batch.c
    src/git_folder.c
    src/git_log.c
    src/git_refs.c
    src/header_account.c
    src/header_code.c
    src/header_declarator.c
    src/header_parts.c
    src/header_reader.c
    src/header_sentence.c
    src/header_tokens.c
    src/history.c
    src/ignore.c
    src/indexer.c
    src/languages.c
    src/layout.c
    src/lexer.c
    src/links.c
    src/markdown.c
    src/memory.c
    src/org_facts.c
    src/org_listing.c
    src/org_repos.c
    src/org_store.c
    src/path.c
    src/pattern.c
    src/places.c
    src/probe.c
    src/process.c
    src/rank.c
    src/reading.c
    src/readme.c
    src/records.c
    src/reference.c
    src/reference_build.c
    src/reference_check.c
    src/reference_page.c
    src/reference_text.c
    src/remote.c
    src/report.c
    src/rule_budget.c
    src/rule_duplicated.c
    src/rule_name_gone.c
    src/rule_on_demand.c
    src/rule_purpose.c
    src/rules.c
    src/schema.c
    src/settings.c
    src/shapes.c
    src/snapshot.c
    src/source_children.c
    src/source_content.c
    src/store.c
    src/string_list.c
    src/target.c
    src/text.c
    src/text_builder.c
    src/walk.c
    src/written.c)
target_include_directories(tarn_objects PUBLIC src ${TARN_GENERATED_FOLDER})
target_link_libraries(tarn_objects PUBLIC tarn_sqlite tarn_cjson)
tarn_strict_warnings(tarn_objects)

add_executable(tarn src/main.c)
target_link_libraries(tarn PRIVATE tarn_objects)
if(WIN32)
    target_link_libraries(tarn PRIVATE shell32)
endif()
tarn_strict_warnings(tarn)

if(CMAKE_SOURCE_DIR STREQUAL PROJECT_SOURCE_DIR)
    enable_testing()
    add_subdirectory(tests)
endif()
