#include "directory.h"
#include "extractor.h"
#include "indexer.h"
#include "languages.h"
#include "layout.h"
#include "memory.h"
#include "path.h"
#include "references.h"
#include "store.h"
#include "test_assert.h"
#include "test_git.h"

#include <stdlib.h>

#define CORE_COMMIT "0123456789abcdef0123456789abcdef01234567"

/** Repos under one org, each without a remote and read at its local `main`; files are given as path, content. */
typedef struct {
    char *root;
    char *work;
    tarn_store *store;
} extract_fixture;

static void open_fixture(const char *work_folder, extract_fixture *made) {
    char *store_path = path_join(work_folder, "cache/index.sqlite");
    made->root = path_join(work_folder, "root");
    made->work = path_join(work_folder, "work");
    directory_make_all(made->work);
    EXPECT_TRUE(tarn_store_open(store_path, &made->store) == 0);
    free(store_path);
}

/** Writes the files of one repo and commits them, with a submodule entry at gitlink_path when it is not NULL. */
static void add_repo(extract_fixture *made, const char *name, const char *const *files, const char *gitlink_path) {
    char *repo = path_join(made->root, name);
    size_t index;
    directory_make_all(repo);
    free(git_in(repo, "init", "-q", "-b", "main", NULL));
    run_git(repo, "config", "core.autocrlf", "false", NULL);
    for (index = 0; files[index] != NULL; index += 2) {
        write_file(repo, files[index], files[index + 1]);
    }
    run_git(repo, "add", "-A", NULL, NULL);
    if (gitlink_path != NULL) {
        char *cacheinfo = memory_allocate(strlen(gitlink_path) + 64);
        strcpy(cacheinfo, "160000," CORE_COMMIT ",");
        strcat(cacheinfo, gitlink_path);
        run_git(repo, "update-index", "--add", "--cacheinfo", cacheinfo);
        free(cacheinfo);
    }
    run_git(repo, "commit", "-q", "-m", "the fixture");
    free(repo);
}

static tarn_index_summary index_fixture(extract_fixture *made) {
    tarn_layout layout;
    tarn_index_options options;
    tarn_index_summary summary;
    options.fetch = 0;
    options.branches = TARN_BRANCHES_REMOTE;
    options.work_folder = made->work;
    memset(&summary, 0, sizeof summary);
    EXPECT_TRUE(tarn_layout_read(made->root, &layout) == 0);
    EXPECT_TRUE(tarn_index_root(made->store, &layout, &options, &summary) == 0);
    tarn_layout_free(&layout);
    return summary;
}

static void free_fixture(extract_fixture *made) {
    tarn_store_close(made->store);
    free(made->root);
    free(made->work);
}

static char *answer(tarn_store *store, const char *sql) {
    sqlite3_stmt *query = NULL;
    char *text = NULL;
    if (sqlite3_prepare_v2(tarn_store_database(store), sql, -1, &query, NULL) == SQLITE_OK &&
        sqlite3_step(query) == SQLITE_ROW && sqlite3_column_text(query, 0) != NULL) {
        text = memory_copy_string((const char *)sqlite3_column_text(query, 0));
    }
    if (query == NULL) {
        fprintf(stderr, "%s: %s\n", sql, sqlite3_errmsg(tarn_store_database(store)));
    }
    sqlite3_finalize(query);
    return text != NULL ? text : memory_copy_string("(none)");
}

static void expect_answer(tarn_store *store, const char *sql, const char *expected) {
    char *actual = answer(store, sql);
    EXPECT_TEXT(actual, expected);
    free(actual);
}

static const char calls_sql[] = "SELECT group_concat(workflow || '@' || coalesce(ref, '') || ' [' || coalesce(inputs, '') "
                                "|| '] ' || file || ':' || line, '; ') FROM (SELECT * FROM fact_calls_workflow ORDER BY "
                                "file, line)";
static const char env_sql[] = "SELECT group_concat(variable || ':' || line, ' ') FROM (SELECT * FROM fact_reads_env "
                              "ORDER BY line)";
static const char pins_sql[] = "SELECT group_concat(target || ' ' || coalesce(pinned, '-') || ' ' || path || ' (' || "
                               "coalesce(note, '') || ') ' || extractor || ' ' || file || ':' || line, '; ') FROM (SELECT * "
                               "FROM fact_pins ORDER BY file, line)";
static const char writes_sql[] = "SELECT group_concat(target || ' ' || resolution || ':' || line, '; ') FROM (SELECT * "
                                 "FROM fact_writes_file ORDER BY line)";
static const char reads_sql[] = "SELECT group_concat(target || ' ' || resolution || ':' || line, '; ') FROM (SELECT * "
                                "FROM fact_reads_file ORDER BY line)";

static const char workflow[] =
    "name: ci\n"
    "on: push\n"
    "env:\n"
    "  TOP_LEVEL: one\n"
    "jobs:\n"
    "  merge:\n"
    "    uses: intisy/workflows/.github/workflows/merge.yml@main # promote\n"
    "    with:\n"
    "      default_branch: main\n"
    "      development_branch: \"development\"\n"
    "    secrets: inherit\n"
    "  local:\n"
    "    uses: ./.github/workflows/build.yml\n"
    "  test:\n"
    "    runs-on: ubuntu-latest\n"
    "    env:\n"
    "      JOB_LEVEL: two\n"
    "    steps:\n"
    "      - uses: actions/checkout@v4\n"
    "      - name: run\n"
    "        env:\n"
    "          STEP_LEVEL: ${{ secrets.TOKEN }}\n"
    "        run: |\n"
    "          echo uses: not/a/.github/workflows/call.yml@main\n"
    "          echo env: NOT_A_KEY\n";

static void workflow_uses_with_ref_and_inputs(const char *work_folder) {
    static const char *const files[] = {".github/workflows/ci.yml", workflow, NULL};
    extract_fixture made;
    open_fixture(work_folder, &made);
    add_repo(&made, "org/app", files, NULL);
    index_fixture(&made);
    expect_answer(made.store, calls_sql,
                  "intisy/workflows/.github/workflows/merge.yml@main [default_branch=main, development_branch=development] "
                  ".github/workflows/ci.yml:7; .github/workflows/build.yml@ [] .github/workflows/ci.yml:13");
    free_fixture(&made);
}

static void workflow_env_keys(const char *work_folder) {
    static const char *const files[] = {".github/workflows/ci.yml", workflow, NULL};
    extract_fixture made;
    open_fixture(work_folder, &made);
    add_repo(&made, "org/app", files, NULL);
    index_fixture(&made);
    expect_answer(made.store, env_sql, "TOP_LEVEL:4 JOB_LEVEL:17 STEP_LEVEL:22 TOKEN:22");
    free_fixture(&made);
}

static void workflow_block_scalar_body_not_read(const char *work_folder) {
    static const char *const files[] = {".github/workflows/ci.yml",
                                        "jobs:\n"
                                        "  test:\n"
                                        "    steps:\n"
                                        "      - run: |\n"
                                        "          uses: x/y/.github/workflows/z.yml@main\n"
                                        "          env:\n"
                                        "            NOT_A_KEY: one\n"
                                        "      - uses: ./.github/workflows/build.yml\n",
                                        NULL};
    extract_fixture made;
    open_fixture(work_folder, &made);
    add_repo(&made, "org/app", files, NULL);
    index_fixture(&made);
    expect_answer(made.store, calls_sql, ".github/workflows/build.yml@ [] .github/workflows/ci.yml:8");
    expect_answer(made.store, env_sql, "(none)");
    free_fixture(&made);
}

static void workflow_bom_before_the_first_key(const char *work_folder) {
    static const char *const files[] = {".github/workflows/ci.yml", "\xef\xbb\xbf" "env:\n  FIRST_KEY: one\n", NULL};
    extract_fixture made;
    open_fixture(work_folder, &made);
    add_repo(&made, "org/app", files, NULL);
    index_fixture(&made);
    expect_answer(made.store, env_sql, "FIRST_KEY:2");
    free_fixture(&made);
}

static void cmake_sibling_is_a_pin_without_commit(const char *work_folder) {
    static const char *const files[] = {
        "CMakeLists.txt",
        "cmake_minimum_required(VERSION 3.15)\n"
        "project(app C)\n"
        "add_subdirectory(${CMAKE_SOURCE_DIR}/siblings/core)\n"
        "add_subdirectory(tests)\n"
        "# add_subdirectory(../commented/out)\n"
        "message(\"add_subdirectory(../in/a/string)\")\n"
        "add_subdirectory(\n"
        "    ../beside/lib\n"
        "    lib-build)\n",
        "tests/CMakeLists.txt", "add_executable(t t.c)\n", NULL};
    extract_fixture made;
    open_fixture(work_folder, &made);
    add_repo(&made, "org/app", files, NULL);
    index_fixture(&made);
    expect_answer(made.store, pins_sql,
                  "core - ${CMAKE_SOURCE_DIR}/siblings/core (commit in a file tarn does not read) cmake CMakeLists.txt:3; "
                  "lib - ../beside/lib (commit in a file tarn does not read) cmake CMakeLists.txt:7");
    free_fixture(&made);
}

static const char pins_by_role_sql[] = "SELECT group_concat(row, '; ') FROM (SELECT f.role || ' ' || p.target AS row FROM "
                                       "fact_pins p JOIN file f ON f.repo = p.repo AND f.path = p.file AND f.blob = p.blob "
                                       "ORDER BY f.role)";

/** One CMakeLists.txt blob on two branches, only one of which tracks the folder it adds: each answers its own. */
static void cmake_sibling_answers_per_branch(const char *work_folder) {
    static const char *const files[] = {"CMakeLists.txt", "add_subdirectory(siblings/core)\n", "siblings/core/x.c",
                                        "int x;\n", NULL};
    extract_fixture made;
    char *repo;
    open_fixture(work_folder, &made);
    add_repo(&made, "org/app", files, NULL);
    repo = path_join(made.root, "org/app");
    run_git(repo, "checkout", "-q", "-b", "development");
    run_git(repo, "rm", "-q", "siblings/core/x.c", NULL);
    run_git(repo, "commit", "-q", "-m", "drop the checkout");
    run_git(repo, "checkout", "-q", "main", NULL);
    index_fixture(&made);
    expect_answer(made.store, pins_by_role_sql, "development core");
    free(repo);
    free_fixture(&made);
}

/** A folder that becomes tracked turns the pin into an ordinary subdirectory although the CMake file did not change. */
static void cmake_sibling_rereads_when_the_folder_appears(const char *work_folder) {
    static const char *const files[] = {"CMakeLists.txt", "add_subdirectory(siblings/core)\n", NULL};
    extract_fixture made;
    char *repo;
    open_fixture(work_folder, &made);
    add_repo(&made, "org/app", files, NULL);
    index_fixture(&made);
    expect_answer(made.store, "SELECT group_concat(target) FROM fact_pins", "core");
    repo = path_join(made.root, "org/app");
    commit_file(repo, "siblings/core/x.c", "int x;\n", "check the sibling out");
    index_fixture(&made);
    expect_answer(made.store, "SELECT count(*) FROM fact_pins", "0");
    free(repo);
    free_fixture(&made);
}

static size_t unread_by(const tarn_index_summary *summary, const char *extractor) {
    size_t index;
    for (index = 0; index < tarn_extractor_count; index++) {
        if (strcmp(tarn_extractors[index]->name, extractor) == 0) {
            return summary->unread[index];
        }
    }
    return (size_t)-1;
}

/** A path CMake computes is a pin at its file and line carrying the expression, never dropped and never unread. */
static void cmake_computed_path_is_a_computed_pin(const char *work_folder) {
    static const char *const files[] = {
        "cmake/weivel.cmake",
        "function(spisor_add_weivel_standard)\n"
        "    spisor_weivel_sibling(core)\n"
        "    add_subdirectory(${spisor_weivel_checkout} ${CMAKE_BINARY_DIR}/weivel/core EXCLUDE_FROM_ALL)\n"
        "endfunction()\n"
        "add_subdirectory(\"${CMAKE_SOURCE_DIR}/libs/$<CONFIG>\")\n"
        "FetchContent_Declare(core GIT_REPOSITORY https://github.com/${CORE_ACCOUNT}/core.git GIT_TAG " CORE_COMMIT ")\n"
        "add_subdirectory(${CMAKE_SOURCE_DIR}/siblings/standard)\n",
        NULL};
    static const char computed_sql[] = "SELECT group_concat(row, '; ') FROM (SELECT target || ' ' || coalesce(pinned, '-') "
                                       "|| ' ' || coalesce(resolution, '-') || ' ' || file || ':' || line AS row FROM "
                                       "fact_pins ORDER BY line)";
    extract_fixture made;
    tarn_index_summary summary;
    open_fixture(work_folder, &made);
    add_repo(&made, "org/app", files, NULL);
    summary = index_fixture(&made);
    expect_answer(made.store, computed_sql,
                  "${spisor_weivel_checkout} - computed cmake/weivel.cmake:3; "
                  "${CMAKE_SOURCE_DIR}/libs/$<CONFIG> - computed cmake/weivel.cmake:5; "
                  "https://github.com/${CORE_ACCOUNT}/core.git " CORE_COMMIT " computed cmake/weivel.cmake:6; "
                  "standard - exact cmake/weivel.cmake:7");
    EXPECT_TRUE(unread_by(&summary, "cmake") == 0);
    free_fixture(&made);
}

static void cmake_fetchcontent_with_commit(const char *work_folder) {
    static const char *const files[] = {
        "CMakeLists.txt",
        "include(FetchContent)\n"
        "FetchContent_Declare(\n"
        "  weivel_core\n"
        "  GIT_REPOSITORY https://github.com/weivel/core.git\n"
        "  GIT_TAG " CORE_COMMIT "\n"
        ")\n"
        "FetchContent_Declare(other GIT_REPOSITORY \"https://github.com/acme/other\" GIT_TAG main)\n",
        NULL};
    extract_fixture made;
    open_fixture(work_folder, &made);
    add_repo(&made, "org/app", files, NULL);
    index_fixture(&made);
    expect_answer(made.store, pins_sql,
                  "weivel/core " CORE_COMMIT " weivel_core () cmake CMakeLists.txt:2; "
                  "acme/other - other (ref main, not a commit) cmake CMakeLists.txt:7");
    free_fixture(&made);
}

static void submodule_with_its_gitlink_commit(const char *work_folder) {
    static const char *const files[] = {
        ".gitmodules", "[submodule \"core\"]\n\tpath = siblings/core\n\turl = https://github.com/weivel/core.git\n", NULL};
    extract_fixture made;
    open_fixture(work_folder, &made);
    add_repo(&made, "org/app", files, "siblings/core");
    index_fixture(&made);
    expect_answer(made.store, pins_sql,
                  "weivel/core " CORE_COMMIT " siblings/core () submodules .gitmodules:1");
    free_fixture(&made);
}

static void moved_gitlink_rereads_the_pin(const char *work_folder) {
    static const char *const files[] = {
        ".gitmodules", "[submodule \"core\"]\n\tpath = siblings/core\n\turl = https://github.com/weivel/core.git\n", NULL};
    extract_fixture made;
    char *repo;
    open_fixture(work_folder, &made);
    add_repo(&made, "org/app", files, "siblings/core");
    index_fixture(&made);
    repo = path_join(made.root, "org/app");
    run_git(repo, "update-index", "--cacheinfo", "160000,fedcba9876543210fedcba9876543210fedcba98,siblings/core", NULL);
    run_git(repo, "commit", "-q", "-m", "bump core");
    index_fixture(&made);
    expect_answer(made.store, "SELECT group_concat(pinned) FROM fact_pins",
                  "fedcba9876543210fedcba9876543210fedcba98");
    free(repo);
    free_fixture(&made);
}

/** `file(CONFIGURE)`, `file(COPY)`, `file(INSTALL)` and `file(COPY_FILE)` write, and the copies read their sources. */
static void cmake_configure_and_copy_write(const char *work_folder) {
    static const char *const files[] = {
        "CMakeLists.txt",
        "file(CONFIGURE OUTPUT generated/header.h CONTENT \"#define X 1\" @ONLY)\n"
        "file(COPY assets/a.png assets/b.png DESTINATION bundle FILE_PERMISSIONS OWNER_READ)\n"
        "file(INSTALL tool.sh DESTINATION ${CMAKE_INSTALL_PREFIX}/bin)\n"
        "file(COPY_FILE template.json out/config.json ONLY_IF_DIFFERENT)\n"
        "file(CONFIGURE CONTENT \"no output\")\n",
        NULL};
    extract_fixture made;
    open_fixture(work_folder, &made);
    add_repo(&made, "org/app", files, NULL);
    index_fixture(&made);
    expect_answer(made.store, writes_sql,
                  "generated/header.h exact:1; bundle exact:2; ${CMAKE_INSTALL_PREFIX}/bin computed:3; "
                  "out/config.json exact:4");
    expect_answer(made.store, reads_sql,
                  "assets/a.png exact:2; assets/b.png exact:2; tool.sh exact:3; template.json exact:4");
    free_fixture(&made);
}

static void cmake_file_writes_exact_and_computed(const char *work_folder) {
    static const char *const files[] = {
        "CMakeLists.txt",
        "file(WRITE \"out/version.txt\" \"1\")\n"
        "file(APPEND ${CMAKE_BINARY_DIR}/generated/log.txt \"line\")\n"
        "file(READ VERSION version_text)\n"
        "configure_file(config.h.in ${CMAKE_BINARY_DIR}/config.h)\n"
        "file(WRITE [[bracketed/path.txt]] \"x\")\n"
        "file(GLOB sources *.c)\n",
        NULL};
    extract_fixture made;
    open_fixture(work_folder, &made);
    add_repo(&made, "org/app", files, NULL);
    index_fixture(&made);
    expect_answer(made.store, writes_sql,
                  "out/version.txt exact:1; ${CMAKE_BINARY_DIR}/generated/log.txt computed:2; "
                  "${CMAKE_BINARY_DIR}/config.h computed:4; bracketed/path.txt exact:5");
    expect_answer(made.store, reads_sql, "VERSION exact:3; config.h.in exact:4");
    free_fixture(&made);
}

static void package_json_git_dependencies(const char *work_folder) {
    static const char *const files[] = {
        "package.json",
        "{\n"
        "  \"name\": \"app\",\n"
        "  \"description\": \"github:not/a#dependency\",\n"
        "  \"dependencies\": {\n"
        "    \"lib\": \"github:acme/lib#" CORE_COMMIT "\",\n"
        "    \"left-pad\": \"^1.0.0\"\n"
        "  },\n"
        "  \"devDependencies\": {\"tool\": \"git+https://github.com/acme/tool.git#main\"}\n"
        "}\n",
        NULL};
    extract_fixture made;
    open_fixture(work_folder, &made);
    add_repo(&made, "org/app", files, NULL);
    index_fixture(&made);
    expect_answer(made.store, pins_sql,
                  "acme/lib " CORE_COMMIT " lib () package_pins package.json:5; "
                  "acme/tool - tool (ref main, not a commit) package_pins package.json:8");
    free_fixture(&made);
}

/** A file in a repo's `vendor/` folder is never extracted, whatever its kind. */
static void vendored_files_not_extracted(const char *work_folder) {
    static const char *const files[] = {"vendor/lib/CMakeLists.txt", "file(WRITE out.txt \"x\")\n",
                                        "vendor/lib/.github/workflows/ci.yml", workflow, NULL};
    extract_fixture made;
    open_fixture(work_folder, &made);
    add_repo(&made, "org/app", files, NULL);
    index_fixture(&made);
    expect_answer(made.store, "SELECT (SELECT count(*) FROM fact_writes_file) + (SELECT count(*) FROM "
                              "fact_calls_workflow) + (SELECT count(*) FROM file WHERE path LIKE 'vendor/%')",
                  "0");
    free_fixture(&made);
}

static char *to_crlf_with_bom(const char *text) {
    char *converted = memory_allocate(2 * strlen(text) + 4);
    char *at = converted;
    memcpy(at, "\xef\xbb\xbf", 3);
    at += 3;
    for (; *text != '\0'; text++) {
        if (*text == '\n') {
            *at++ = '\r';
        }
        *at++ = *text;
    }
    *at = '\0';
    return converted;
}

static const char cmake_text[] = "add_subdirectory(${CMAKE_SOURCE_DIR}/siblings/core)\n"
                                 "file(WRITE \"out/version.txt\" \"1\")\n"
                                 "FetchContent_Declare(core GIT_REPOSITORY https://github.com/weivel/core.git\n"
                                 "  GIT_TAG " CORE_COMMIT ")\n";

/** Review Focus 5: CRLF, a BOM and a non-ASCII path index the same as LF and ASCII, in a workflow and a CMake file. */
static void crlf_bom_and_non_ascii_extract_as_plain(const char *work_folder) {
    char *crlf_workflow = to_crlf_with_bom(workflow);
    char *crlf_cmake = to_crlf_with_bom(cmake_text);
    const char *plain_files[] = {".github/workflows/ci.yml", workflow, "build/CMakeLists.txt", cmake_text, NULL};
    const char *odd_files[] = {".github/workflows/\xc3\xbc" "ber.yml", crlf_workflow,
                               "b\xc3\xa4u/CMakeLists.txt", crlf_cmake, NULL};
    static const char facts_sql[] =
        "SELECT group_concat(row, '; ') FROM (SELECT kind || ' ' || detail || ':' || line AS row FROM ("
        "SELECT repo, 'calls' AS kind, workflow || '@' || coalesce(ref, '') || ' ' || coalesce(inputs, '') AS detail, "
        "line FROM fact_calls_workflow UNION ALL SELECT repo, 'env', variable, line FROM fact_reads_env UNION ALL "
        "SELECT repo, 'pins', target || ' ' || coalesce(pinned, '-'), line FROM fact_pins UNION ALL SELECT repo, "
        "'writes', target || ' ' || resolution, line FROM fact_writes_file) WHERE repo = '%s' ORDER BY kind, line, "
        "detail)";
    char sql[2048];
    char *plain;
    char *odd;
    extract_fixture made;
    open_fixture(work_folder, &made);
    add_repo(&made, "org/plain", plain_files, NULL);
    add_repo(&made, "org/odd", odd_files, NULL);
    index_fixture(&made);
    snprintf(sql, sizeof sql, facts_sql, "org/plain");
    plain = answer(made.store, sql);
    snprintf(sql, sizeof sql, facts_sql, "org/odd");
    odd = answer(made.store, sql);
    EXPECT_TRUE(strcmp(plain, "(none)") != 0);
    EXPECT_TEXT(odd, plain);
    expect_answer(made.store, "SELECT count(*) FROM fact_calls_workflow WHERE file = '.github/workflows/\xc3\xbc" "ber.yml'",
                  "2");
    free(plain);
    free(odd);
    free(crlf_workflow);
    free(crlf_cmake);
    free_fixture(&made);
}

static void unread_constructs_counted(const char *work_folder) {
    static const char *const files[] = {
        ".github/workflows/ci.yml",
        "jobs:\n"
        "  dynamic:\n"
        "    uses: ${{ inputs.workflow }}\n"
        "  flow:\n"
        "    uses: acme/workflows/.github/workflows/x.yml@v1\n"
        "    with: { a: b }\n",
        NULL};
    extract_fixture made;
    tarn_index_summary summary;
    size_t index;
    size_t unread = 0;
    open_fixture(work_folder, &made);
    add_repo(&made, "org/app", files, NULL);
    summary = index_fixture(&made);
    for (index = 0; index < tarn_extractor_count; index++) {
        if (strcmp(tarn_extractors[index]->name, "workflow") == 0) {
            unread = summary.unread[index];
        }
    }
    EXPECT_TRUE(unread == 2);
    expect_answer(made.store, calls_sql, "acme/workflows/.github/workflows/x.yml@v1 [] .github/workflows/ci.yml:5");
    free_fixture(&made);
}

static const char references_sql[] = "SELECT group_concat(identifier || ':' || line, ' ') FROM (SELECT * FROM "
                                     "fact_references WHERE file = '%s' ORDER BY identifier)";

static void expect_references(tarn_store *store, const char *file, const char *expected) {
    char sql[512];
    snprintf(sql, sizeof sql, references_sql, file);
    expect_answer(store, sql, expected);
}

static void identifiers_skip_comments_and_strings(const char *work_folder) {
    static const char *const files[] = {
        "src/a.c",
        "/* hidden_one */\n"
        "int visible(void) {\n"
        "    return call_me(\"hidden_two\", 'h'); // hidden_three\n"
        "}\n",
        "tools/run.sh", "# hidden_four\nrun_tool \"hidden_five\" $HOME_DIR 'hidden_six'\n",
        "CMakeLists.txt", "set(MY_VAR \"hidden_seven\") # hidden_eight\n#[[ hidden_nine ]]\n", NULL};
    extract_fixture made;
    open_fixture(work_folder, &made);
    add_repo(&made, "org/app", files, NULL);
    index_fixture(&made);
    expect_references(made.store, "src/a.c", "call_me:3 int:2 return:3 visible:2 void:2");
    expect_references(made.store, "tools/run.sh", "HOME_DIR:2 run_tool:2");
    expect_references(made.store, "CMakeLists.txt", "MY_VAR:1 set:1");
    expect_answer(made.store, "SELECT count(*) FROM fact_references WHERE identifier LIKE 'hidden%'", "0");
    free_fixture(&made);
}

/**
 * Names are posted only from a language lexed by its own rules: a template literal and JSX text are string content,
 * a shell heredoc and a Java text block are text, and Python and PowerShell, which no rule here reads right, post
 * nothing.
 */
static void identifiers_only_from_languages_read_by_their_rules(const char *work_folder) {
    static const char *const files[] = {
        "web/view.tsx",
        "import { render } from \"react\";\n"
        "export function Panel(props) {\n"
        "  const label = `the ${props.count} processes are running`;\n"
        "  return <div className=\"panel\">\n"
        "    Every one of the processes stays here.\n"
        "    {props.items.map((item) => <span key={item}>{item}</span>)}\n"
        "  </div>;\n"
        "}\n",
        "web/pick.tsx", "export const pick = <T,>(value: T) => value;\nconst again = pick(1) < 2;\n",
        "tools/notes.sh", "cat <<'EOF'\nthe processes are listed here\nEOF\nlist_them \"$1\"\n",
        "src/Text.java", "class Text {\n  String body = \"\"\"\n    the processes run\n    \"\"\";\n}\n",
        "tools/run.py", "def run_processes():\n    return processes\n",
        "tools/run.ps1", "function Start-Processes { $processes }\n",
        "app/Main.swift", "let note = #\"the \"processes\" run\"#\n",
        "app/main.dart", "var note = r'the processes run';\n",
        "src/Paths.groovy", "def note = /the processes run/\n",
        "build.gradle", "def note = /the processes run/\n", NULL};
    extract_fixture made;
    open_fixture(work_folder, &made);
    add_repo(&made, "org/app", files, NULL);
    index_fixture(&made);
    expect_answer(made.store, "SELECT group_concat(DISTINCT file) FROM fact_references WHERE identifier = 'processes'",
                  "(none)");
    expect_answer(made.store, "SELECT group_concat(identifier, ' ') FROM (SELECT identifier FROM fact_references WHERE "
                              "file = 'web/view.tsx' ORDER BY identifier)",
                  "Panel className const div export from function import item items key label map props render "
                  "return span");
    expect_answer(made.store, "SELECT group_concat(identifier, ' ') FROM (SELECT identifier FROM fact_references WHERE "
                              "file = 'web/pick.tsx' ORDER BY identifier)",
                  "T again const export pick value");
    expect_answer(made.store, "SELECT group_concat(identifier, ' ') FROM (SELECT identifier FROM fact_references WHERE "
                              "file = 'tools/notes.sh' ORDER BY identifier)",
                  "cat list_them");
    expect_answer(made.store, "SELECT group_concat(identifier, ' ') FROM (SELECT identifier FROM fact_references WHERE "
                              "file = 'src/Text.java' ORDER BY identifier)",
                  "String Text body class");
    expect_answer(made.store, "SELECT count(*) FROM fact_references WHERE file LIKE 'tools/run.%'", "0");
    expect_answer(made.store,
                  "SELECT count(*) FROM fact_references WHERE file IN ('app/Main.swift', 'app/main.dart', "
                  "'src/Paths.groovy', 'build.gradle')",
                  "0");
    free_fixture(&made);
}

static void identifiers_posted_once_per_file(const char *work_folder) {
    static const char *const files[] = {"lib/b.ts", "run();\n\nrun(); run();\nexport const other = run;\n", NULL};
    extract_fixture made;
    open_fixture(work_folder, &made);
    add_repo(&made, "org/app", files, NULL);
    index_fixture(&made);
    expect_references(made.store, "lib/b.ts", "const:4 export:4 other:4 run:1");
    free_fixture(&made);
}

static void vendored_code_never_posted(const char *work_folder) {
    static const char *const files[] = {"vendor/lib/x.c", "int vendored_symbol;\n", "third/vendor/y.h",
                                        "int deeper_symbol;\n", "src/z.c", "int own_symbol;\n", NULL};
    extract_fixture made;
    open_fixture(work_folder, &made);
    add_repo(&made, "org/app", files, NULL);
    index_fixture(&made);
    expect_answer(made.store, "SELECT group_concat(DISTINCT file) FROM fact_references", "src/z.c");
    free_fixture(&made);
}

/** A file whose blob changed leaves no fact and no content row of its old blob behind. */
static void changed_file_forgets_its_old_facts(const char *work_folder) {
    static const char *const files[] = {".github/workflows/ci.yml", "env:\n  OLD_NAME: one\n", NULL};
    extract_fixture made;
    char *repo;
    open_fixture(work_folder, &made);
    add_repo(&made, "org/app", files, NULL);
    index_fixture(&made);
    repo = path_join(made.root, "org/app");
    commit_file(repo, ".github/workflows/ci.yml", "env:\n  NEW_NAME: two\n", "rename");
    index_fixture(&made);
    expect_answer(made.store, env_sql, "NEW_NAME:2");
    expect_answer(made.store, "SELECT count(*) FROM content", "1");
    expect_answer(made.store, "SELECT count(*) FROM fact_reads_env_data", "1");
    free(repo);
    free_fixture(&made);
}

static const char resolved_pins_sql[] = "SELECT group_concat(row, '; ') FROM (SELECT target || ' ' || resolution || ' ' || "
                                        "path || ' ' || file || ':' || line AS row FROM fact_pins ORDER BY file, line, "
                                        "target)";

/** A variable `set` once in the file, with CACHE, resolves at file level and inside a function that reads it. */
static void cmake_variable_set_once_resolves(const char *work_folder) {
    static const char *const files[] = {
        "CMakeLists.txt",
        "set(CORE_DIR ${PROJECT_SOURCE_DIR}/siblings/core CACHE PATH \"The core\")\n"
        "if(NOT TARGET weivel_core)\n"
        "    add_subdirectory(${CORE_DIR} core EXCLUDE_FROM_ALL)\n"
        "endif()\n"
        "set(STANDARD_DIR ${PROJECT_SOURCE_DIR}/siblings/standard CACHE PATH \"The standard\")\n"
        "function(add_the_standard)\n"
        "    if(NOT TARGET weivel_standard)\n"
        "        add_subdirectory(${STANDARD_DIR} ${PROJECT_BINARY_DIR}/standard EXCLUDE_FROM_ALL)\n"
        "    endif()\n"
        "endfunction()\n",
        NULL};
    extract_fixture made;
    open_fixture(work_folder, &made);
    add_repo(&made, "org/app", files, NULL);
    index_fixture(&made);
    expect_answer(made.store, resolved_pins_sql,
                  "core exact ${PROJECT_SOURCE_DIR}/siblings/core CMakeLists.txt:3; "
                  "standard exact ${PROJECT_SOURCE_DIR}/siblings/standard CMakeLists.txt:8");
    free_fixture(&made);
}

/** A function that hands a variable back with PARENT_SCOPE is read at the call nearest before each use. */
static void cmake_function_hands_back_a_variable(const char *work_folder) {
    static const char *const files[] = {
        "cmake/weivel.cmake",
        "function(spisor_weivel_sibling sibling)\n"
        "    set(checkout ${CMAKE_SOURCE_DIR}/siblings/${sibling})\n"
        "    set(spisor_weivel_checkout ${checkout} PARENT_SCOPE)\n"
        "endfunction()\n"
        "function(spisor_add_weivel_standard)\n"
        "    spisor_weivel_sibling(core)\n"
        "    add_subdirectory(${spisor_weivel_checkout} ${CMAKE_BINARY_DIR}/weivel/core EXCLUDE_FROM_ALL)\n"
        "    spisor_weivel_sibling(standard)\n"
        "    add_subdirectory(${spisor_weivel_checkout} ${CMAKE_BINARY_DIR}/weivel/standard EXCLUDE_FROM_ALL)\n"
        "endfunction()\n"
        "function(spisor_add_weivel)\n"
        "    set(siblings ${CMAKE_SOURCE_DIR}/siblings)\n"
        "    spisor_weivel_sibling(c)\n"
        "    set(C_CORE ${siblings}/core/include CACHE PATH \"The core's headers\")\n"
        "    add_subdirectory(${spisor_weivel_checkout} ${CMAKE_BINARY_DIR}/weivel/c EXCLUDE_FROM_ALL)\n"
        "endfunction()\n",
        NULL};
    extract_fixture made;
    open_fixture(work_folder, &made);
    add_repo(&made, "org/app", files, NULL);
    index_fixture(&made);
    expect_answer(made.store, resolved_pins_sql,
                  "core exact ${CMAKE_SOURCE_DIR}/siblings/core cmake/weivel.cmake:7; "
                  "standard exact ${CMAKE_SOURCE_DIR}/siblings/standard cmake/weivel.cmake:9; "
                  "c exact ${CMAKE_SOURCE_DIR}/siblings/c cmake/weivel.cmake:15");
    free_fixture(&made);
}

/** A function's parameter is read at each call in the file, one fact per distinct argument. */
static void cmake_parameter_read_at_each_call(const char *work_folder) {
    static const char *const files[] = {
        "CMakeLists.txt",
        "function(add_sibling name)\n"
        "    add_subdirectory(${CMAKE_SOURCE_DIR}/siblings/${name})\n"
        "    file(WRITE generated/${name}.txt \"x\")\n"
        "endfunction()\n"
        "add_sibling(core)\n"
        "add_sibling(standard)\n",
        NULL};
    extract_fixture made;
    open_fixture(work_folder, &made);
    add_repo(&made, "org/app", files, NULL);
    index_fixture(&made);
    expect_answer(made.store, resolved_pins_sql,
                  "core exact ${CMAKE_SOURCE_DIR}/siblings/core CMakeLists.txt:2; "
                  "standard exact ${CMAKE_SOURCE_DIR}/siblings/standard CMakeLists.txt:2");
    expect_answer(made.store,
                  "SELECT group_concat(target || ' ' || resolution || ' ' || coalesce(via, '-'), '; ') FROM (SELECT * "
                  "FROM fact_writes_file ORDER BY target)",
                  "generated/core.txt exact generated/${name}.txt; generated/standard.txt exact generated/${name}.txt");
    free_fixture(&made);
}

/** A variable set in a branch the use is not inside, or changed by a command other than `set`, stays computed. */
static void cmake_unsure_variable_stays_computed(const char *work_folder) {
    static const char *const files[] = {
        "CMakeLists.txt",
        "if(WIN32)\n"
        "    set(PLACE ${CMAKE_SOURCE_DIR}/siblings/windows)\n"
        "else()\n"
        "    set(PLACE ${CMAKE_SOURCE_DIR}/siblings/posix)\n"
        "endif()\n"
        "add_subdirectory(${PLACE})\n"
        "set(LISTED ${CMAKE_SOURCE_DIR}/siblings/one)\n"
        "list(APPEND LISTED two)\n"
        "add_subdirectory(${LISTED})\n",
        NULL};
    extract_fixture made;
    open_fixture(work_folder, &made);
    add_repo(&made, "org/app", files, NULL);
    index_fixture(&made);
    expect_answer(made.store, resolved_pins_sql,
                  "${PLACE} computed ${PLACE} CMakeLists.txt:6; ${LISTED} computed ${LISTED} CMakeLists.txt:9");
    free_fixture(&made);
}

/** A name inside a generator expression is code, quoted or not, nested or not, and is posted. */
static void identifiers_inside_generator_expressions(const char *work_folder) {
    static const char *const files[] = {
        "CMakeLists.txt",
        "add_library(all STATIC $<TARGET_OBJECTS:runtime_processes_definition>)\n"
        "add_test(NAME run COMMAND \"$<TARGET_FILE:runner_tool>\")\n"
        "target_link_libraries(all PRIVATE $<$<CONFIG:Debug>:$<TARGET_NAME:debug_helper>>)\n"
        "message(\"plain_words are not posted\")\n",
        NULL};
    extract_fixture made;
    open_fixture(work_folder, &made);
    add_repo(&made, "org/app", files, NULL);
    index_fixture(&made);
    expect_references(made.store, "CMakeLists.txt",
                      "COMMAND:2 CONFIG:3 Debug:3 NAME:2 PRIVATE:3 STATIC:1 TARGET_FILE:2 TARGET_NAME:3 TARGET_OBJECTS:1 "
                      "add_library:1 add_test:2 all:1 debug_helper:3 message:4 run:2 runner_tool:2 "
                      "runtime_processes_definition:1 target_link_libraries:3");
    free_fixture(&made);
}

/** A reusable call's `secrets:` and a step's `with:` read the secrets and variables their expressions pass. */
static void workflow_secrets_and_with_names(const char *work_folder) {
    static const char *const files[] = {".github/workflows/deploy.yml",
                                        "on:\n"
                                        "  workflow_call:\n"
                                        "    secrets:\n"
                                        "      DECLARED:\n"
                                        "        required: true\n"
                                        "jobs:\n"
                                        "  deploy:\n"
                                        "    uses: acme/workflows/.github/workflows/deploy.yml@main\n"
                                        "    secrets:\n"
                                        "      API_TOKEN: ${{ secrets.CLOUDFLARE_API_TOKEN }}\n"
                                        "      ACCOUNT: ${{ vars.CLOUDFLARE_ACCOUNT_ID }}\n"
                                        "  other:\n"
                                        "    uses: acme/workflows/.github/workflows/merge.yml@main\n"
                                        "    secrets: inherit\n"
                                        "  build:\n"
                                        "    steps:\n"
                                        "      - uses: actions/setup-node@v4\n"
                                        "        with:\n"
                                        "          token: ${{ secrets.NPM_TOKEN }}\n"
                                        "          version: 20\n"
                                        "          plain: no_expression.secrets.NOT_ONE\n",
                                        NULL};
    extract_fixture made;
    open_fixture(work_folder, &made);
    add_repo(&made, "org/app", files, NULL);
    index_fixture(&made);
    expect_answer(made.store, env_sql, "CLOUDFLARE_API_TOKEN:10 CLOUDFLARE_ACCOUNT_ID:11 NPM_TOKEN:19");
    expect_answer(made.store,
                  "SELECT group_concat(variable || ' to ' || coalesce(passed_to, '-'), '; ') FROM (SELECT * FROM "
                  "fact_reads_env ORDER BY line)",
                  "CLOUDFLARE_API_TOKEN to acme/workflows/.github/workflows/deploy.yml@main; CLOUDFLARE_ACCOUNT_ID to "
                  "acme/workflows/.github/workflows/deploy.yml@main; NPM_TOKEN to actions/setup-node@v4");
    free_fixture(&made);
}

/** Whether a `, `-separated list holds the name as one of its items. */
static int list_holds(const char *list, const char *name) {
    size_t length = strlen(name);
    const char *at = list;
    while ((at = strstr(at, name)) != NULL) {
        if ((at == list || at[-1] == ' ') && (at[length] == '\0' || at[length] == ',')) {
            return 1;
        }
        at += length;
    }
    return 0;
}

static const tarn_extractor *extractor_named(const char *name) {
    size_t index;
    for (index = 0; index < tarn_extractor_count; index++) {
        if (strcmp(tarn_extractors[index]->name, name) == 0) {
            return tarn_extractors[index];
        }
    }
    return NULL;
}

/**
 * Every suffix the language table counts is either read by the identifier index or named, by its language or by
 * itself, in the list every answer about references prints, and never both.
 */
static void every_code_extension_extracted_or_listed(const char *work_folder) {
    const tarn_extractor *identifiers = extractor_named("identifiers");
    size_t index;
    (void)work_folder;
    EXPECT_TRUE(identifiers != NULL);
    EXPECT_TRUE(identifiers != NULL && identifiers->claims("CMakeLists.txt"));
    for (index = 0; identifiers != NULL && index < tarn_language_suffix_count(); index++) {
        const char *language;
        const char *suffix = tarn_language_suffix(index, &language);
        char *file = sqlite3_mprintf("code%s", suffix);
        int extracted = identifiers->claims(file) != 0;
        int listed = list_holds(TARN_REFERENCES_NOT_EXTRACTED, language) ||
                     list_holds(TARN_REFERENCES_NOT_EXTRACTED, suffix);
        if (extracted == listed) {
            fprintf(stderr, "%s (%s) is %s\n", suffix, language,
                    extracted ? "both extracted and listed as not extracted" : "neither extracted nor listed");
        }
        EXPECT_TRUE(extracted != listed);
        sqlite3_free(file);
    }
}

static const test_case cases[] = {
    {"cmake-configure-and-copy-write", cmake_configure_and_copy_write},
    {"every-code-extension-extracted-or-listed", every_code_extension_extracted_or_listed},
    {"workflow-uses-with-ref-and-inputs", workflow_uses_with_ref_and_inputs},
    {"workflow-env-keys", workflow_env_keys},
    {"workflow-block-scalar-body-not-read", workflow_block_scalar_body_not_read},
    {"workflow-bom-before-the-first-key", workflow_bom_before_the_first_key},
    {"cmake-sibling-is-a-pin-without-commit", cmake_sibling_is_a_pin_without_commit},
    {"cmake-sibling-answers-per-branch", cmake_sibling_answers_per_branch},
    {"cmake-sibling-rereads-when-the-folder-appears", cmake_sibling_rereads_when_the_folder_appears},
    {"cmake-computed-path-is-a-computed-pin", cmake_computed_path_is_a_computed_pin},
    {"cmake-fetchcontent-with-commit", cmake_fetchcontent_with_commit},
    {"submodule-with-its-gitlink-commit", submodule_with_its_gitlink_commit},
    {"moved-gitlink-rereads-the-pin", moved_gitlink_rereads_the_pin},
    {"cmake-file-writes-exact-and-computed", cmake_file_writes_exact_and_computed},
    {"package-json-git-dependencies", package_json_git_dependencies},
    {"vendored-files-not-extracted", vendored_files_not_extracted},
    {"crlf-bom-and-non-ascii-extract-as-plain", crlf_bom_and_non_ascii_extract_as_plain},
    {"unread-constructs-counted", unread_constructs_counted},
    {"identifiers-skip-comments-and-strings", identifiers_skip_comments_and_strings},
    {"identifiers-only-from-languages-read-by-their-rules", identifiers_only_from_languages_read_by_their_rules},
    {"identifiers-posted-once-per-file", identifiers_posted_once_per_file},
    {"vendored-code-never-posted", vendored_code_never_posted},
    {"changed-file-forgets-its-old-facts", changed_file_forgets_its_old_facts},
    {"cmake-variable-set-once-resolves", cmake_variable_set_once_resolves},
    {"cmake-function-hands-back-a-variable", cmake_function_hands_back_a_variable},
    {"cmake-parameter-read-at-each-call", cmake_parameter_read_at_each_call},
    {"cmake-unsure-variable-stays-computed", cmake_unsure_variable_stays_computed},
    {"identifiers-inside-generator-expressions", identifiers_inside_generator_expressions},
    {"workflow-secrets-and-with-names", workflow_secrets_and_with_names},
};

int main(int argument_count, char **arguments) {
    return test_run_named(cases, sizeof cases / sizeof cases[0], argument_count, arguments);
}
