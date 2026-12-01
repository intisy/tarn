#include "check.h"
#include "check_index.h"
#include "directory.h"
#include "memory.h"
#include "path.h"
#include "process.h"
#include "report.h"
#include "test_assert.h"
#include "test_git.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef _WIN32
#include <sys/stat.h>
#endif

/** A process id no process holds: above Linux's highest and, its low bits ignored, far above any Windows one. */
#define DEAD_PROCESS_ID 4194300L
/** A process that runs for as long as the system does: init on POSIX, the System process on Windows. */
#ifdef _WIN32
#define LIVE_PROCESS_ID 4L
#else
#define LIVE_PROCESS_ID 1L
#endif

#define VERSION_LINE "tarn 2\n"

/** A repo whose docs tree is only `docs/VERSION` and `docs/README.md`, committed on `main`. */
static char *make_repo(const char *work_folder, const char *name, const char *readme, const char *code_path,
                       const char *code) {
    char *repo = path_join(work_folder, name);
    directory_make_all(repo);
    free(git_in(repo, "init", "-q", "-b", "main", NULL));
    run_git(repo, "config", "core.autocrlf", "false", NULL);
    write_file(repo, "docs/VERSION", VERSION_LINE);
    write_file(repo, "docs/README.md", readme);
    commit_file(repo, code_path, code, "the first version");
    return repo;
}

static char *temporary_folder(const char *work_folder) {
    char *folder = path_join(work_folder, "temporary");
    directory_make_all(folder);
    return folder;
}

/** Runs the check with a temporary folder under the work folder, keeping only the findings of rules starting prefix. */
static char *findings(const char *work_folder, const char *repo, int quick, const char *prefix) {
    char *temporary = temporary_folder(work_folder);
    check_options options;
    report out;
    char *kept = memory_copy_string("");
    size_t length = 0;
    size_t index;
    memset(&options, 0, sizeof options);
    options.quick = quick;
    options.temporary_folder = temporary;
    report_init(&out);
    EXPECT_TRUE(check_tree(repo, &options, &out) == CHECK_DONE);
    for (index = 0; index < out.count; index++) {
        const report_entry *entry = &out.entries[index];
        if (strncmp(entry->rule, prefix, strlen(prefix)) == 0) {
            const char *severity = entry->severity == SEVERITY_REFUSED ? "refused" : "warned";
            size_t added = strlen(severity) + strlen(entry->path) + strlen(entry->rule) + 32;
            kept = memory_resize(kept, length + added);
            length += (size_t)sprintf(kept + length, "%s %s:%zu %s\n", severity, entry->path, entry->line,
                                      entry->rule);
        }
    }
    report_free(&out);
    free(temporary);
    return kept;
}

static void expect_findings(const char *work_folder, const char *repo, const char *expected) {
    char *actual = findings(work_folder, repo, 0, "name-gone");
    EXPECT_TEXT(actual, expected);
    free(actual);
}

static void expect_temporary_folder_left_empty(const char *work_folder) {
    char *temporary = temporary_folder(work_folder);
    directory_listing listing;
    EXPECT_TRUE(directory_list(temporary, &listing) == 0);
    EXPECT_TRUE(listing.count == 0);
    directory_listing_free(&listing);
    free(temporary);
}

static void name_gone_refused_in_its_repo(const char *work_folder) {
    char *repo = make_repo(work_folder, "engine", "The engine. Call `engine_start` first.\n", "include/engine.h",
                           "int engine_start(void);\n");
    commit_file(repo, "include/engine.h", "int engine_begin(void);\n", "rename the start");
    expect_findings(work_folder, repo, "refused docs/README.md:1 name-gone\n");
    expect_temporary_folder_left_empty(work_folder);
    free(repo);
}

static void name_gone_only_referenced_refused(const char *work_folder) {
    char *repo = make_repo(work_folder, "user", "The user. It calls `engine_start` once.\n", "src/user.c",
                           "int engine_start(void);\nint main(void) { return engine_start(); }\n");
    write_file(repo, "src/user.c", "int engine_begin(void);\nint main(void) { return engine_begin(); }\n");
    write_file(repo, "src/user.h", "int user_run(void);\n");
    run_git(repo, "add", "-A", NULL, NULL);
    run_git(repo, "commit", "-q", "-m", "follow the engine's rename");
    expect_findings(work_folder, repo, "refused docs/README.md:1 name-gone\n");
    free(repo);
}

static void name_gone_defined_in_a_c_file_refused(const char *work_folder) {
    char *repo = make_repo(work_folder, "static", "The static repo. It keeps `owned_c_only()` to itself.\n",
                           "src/a.c", "static int owned_c_only(void) { return 0; }\n");
    commit_file(repo, "src/a.c", "static int renamed_thing(void) { return 0; }\n", "rename the helper");
    expect_findings(work_folder, repo, "refused docs/README.md:1 name-gone\n");
    free(repo);
}

static void unmakeable_index_skips_with_a_reason(const char *work_folder) {
    char *repo = make_repo(work_folder, "nowhere", "The nowhere repo. Call `nowhere_start` first.\n",
                           "include/nowhere.h", "int nowhere_start(void);\n");
    char *missing = path_join(work_folder, "no-such-folder");
    check_options options;
    report out;
    size_t index;
    int skipped = 0;
    commit_file(repo, "include/nowhere.h", "int nowhere_begin(void);\n", "rename the start");
    memset(&options, 0, sizeof options);
    options.temporary_folder = missing;
    report_init(&out);
    EXPECT_TRUE(check_tree(repo, &options, &out) == CHECK_DONE);
    for (index = 0; index < out.count; index++) {
        skipped += strcmp(out.entries[index].rule, "name-gone-skipped") == 0 &&
                   out.entries[index].severity == SEVERITY_WARNED && strstr(out.entries[index].text, missing) != NULL;
    }
    EXPECT_TRUE(skipped == 1);
    report_free(&out);
    free(missing);
    free(repo);
}

static char *check_folder_named(const char *temporary, long process_id, int attempt) {
    char name[64];
    snprintf(name, sizeof name, "tarn-check-%ld-%d", process_id, attempt);
    return path_join(temporary, name);
}

static void leave_folder_with_a_file(const char *folder) {
    char *file = path_join(folder, "index.sqlite");
    directory_make_all(folder);
    EXPECT_TRUE(directory_replace_file(file, "left", 4) == 0);
    free(file);
}

static void dead_process_folders_swept(const char *work_folder) {
    char *repo = make_repo(work_folder, "sweep", "The sweep repo. Call `sweep_start` first.\n", "include/sweep.h",
                           "int sweep_start(void);\n");
    char *temporary = temporary_folder(work_folder);
    char *dead = check_folder_named(temporary, DEAD_PROCESS_ID, 0);
    char *live = check_folder_named(temporary, LIVE_PROCESS_ID, 9);
    char *actual;
    leave_folder_with_a_file(dead);
    leave_folder_with_a_file(live);
    commit_file(repo, "include/sweep.h", "int sweep_begin(void);\n", "rename the start");
    actual = findings(work_folder, repo, 0, "name-gone");
    EXPECT_TEXT(actual, "refused docs/README.md:1 name-gone\n");
    EXPECT_TRUE(!directory_is_directory(dead));
    EXPECT_TRUE(directory_is_directory(live));
    free(actual);
    free(live);
    free(dead);
    free(temporary);
    free(repo);
}

static void index_folder_is_private(const char *work_folder) {
    char *repo = make_repo(work_folder, "private", "The private repo.\n", "src/private.c", "int a;\n");
    char *temporary = temporary_folder(work_folder);
    check_index *index = check_index_open(temporary, repo);
    directory_listing listing;
    EXPECT_TRUE(index != NULL);
    EXPECT_TRUE(directory_list(temporary, &listing) == 0 && listing.count == 1);
#ifndef _WIN32
    if (listing.count == 1) {
        char *folder = path_join(temporary, listing.entries[0].name);
        struct stat status;
        EXPECT_TRUE(stat(folder, &status) == 0 && (status.st_mode & 0777) == 0700);
        free(folder);
    }
#endif
    directory_listing_free(&listing);
    check_index_close(index);
    free(temporary);
    free(repo);
}

static void ordinary_words_in_backticks_not_flagged(const char *work_folder) {
    char *repo = make_repo(work_folder, "plain",
                           "The plain repo. It runs `quietly`, prints `ordinary`, calls `plain_run` and reads "
                           "`src/plain.c`.\n",
                           "src/plain.c",
                           "/* quietly */\nint plain_run(void) { const char *text = \"ordinary\"; return text[0]; }\n");
    commit_file(repo, "src/plain.c", "int plain_run(void) { return 0; }\n", "drop the comment and the string");
    expect_findings(work_folder, repo, "");
    free(repo);
}

static void name_still_in_an_unextracted_file_not_flagged(const char *work_folder) {
    char *repo = make_repo(work_folder, "kinds", "The kinds repo. It answers `pins`.\n", "src/upgrade.c",
                           "int pins(void) { return 0; }\n");
    write_file(repo, "src/kinds.def", "KIND(pins, \"what a repo pins\")\n");
    run_git(repo, "add", "-A", NULL, NULL);
    run_git(repo, "commit", "-q", "-m", "define the kind");
    run_git(repo, "rm", "-q", "src/upgrade.c", NULL);
    run_git(repo, "commit", "-q", "-m", "delete the upgrade");
    expect_findings(work_folder, repo, "");
    free(repo);
}

static void name_gone_path_refused(const char *work_folder) {
    char *repo = make_repo(work_folder, "paths", "The paths repo. Its loop is `src/old.c`.\n", "src/old.c",
                           "int loop(void) { return 0; }\n");
    run_git(repo, "mv", "src/old.c", "src/new.c", NULL);
    run_git(repo, "commit", "-q", "-m", "rename the loop file");
    expect_findings(work_folder, repo, "refused docs/README.md:1 name-gone\n");
    free(repo);
}

static void line_written_after_the_name_went_not_flagged(const char *work_folder) {
    char *repo = make_repo(work_folder, "late", "The late repo.\n", "include/late.h", "int late_start(void);\n");
    commit_file(repo, "include/late.h", "int late_begin(void);\n", "rename the start");
    commit_file(repo, "docs/README.md", "The late repo. It once had `late_start`.\n", "name the old start");
    expect_findings(work_folder, repo, "");
    free(repo);
}

static void uncommitted_line_not_flagged(const char *work_folder) {
    char *repo = make_repo(work_folder, "draft", "The draft repo.\n", "include/draft.h", "int draft_start(void);\n");
    commit_file(repo, "include/draft.h", "int draft_begin(void);\n", "rename the start");
    write_file(repo, "docs/README.md", "The draft repo. Call `draft_start`.\n");
    expect_findings(work_folder, repo, "");
    free(repo);
}

static void shallow_clone_skips_name_gone(const char *work_folder) {
    char *repo = make_repo(work_folder, "deep", "The deep repo. Call `deep_start` first.\n", "include/deep.h",
                           "int deep_start(void);\n");
    char *clone = path_join(work_folder, "shallow");
    char *source = memory_copy_string("file://");
    commit_file(repo, "include/deep.h", "int deep_begin(void);\n", "rename the start");
    source = memory_resize(source, strlen(source) + strlen(repo) + 2);
    strcat(source, repo[0] == '/' ? "" : "/");
    strcat(source, repo);
    free(git_in(work_folder, "clone", "-q", "--depth", "1", source, clone, NULL));
    expect_findings(work_folder, clone, "warned .:0 name-gone-skipped\n");
    free(source);
    free(clone);
    free(repo);
}

static void fenced_code_not_flagged(const char *work_folder) {
    char *repo = make_repo(work_folder, "fenced", "The fenced repo.\n\n```c\nint value = `fenced_start`;\n```\n",
                           "include/fenced.h", "int fenced_start(void);\n");
    commit_file(repo, "include/fenced.h", "int fenced_begin(void);\n", "rename the start");
    expect_findings(work_folder, repo, "");
    free(repo);
}

static void each_line_judged_at_its_own_commit(const char *work_folder) {
    char *repo = make_repo(work_folder, "two", "The two repo. Call `two_start` first.\n", "include/two.h",
                           "int two_start(void);\n");
    commit_file(repo, "include/two.h", "int two_begin(void);\n", "rename the start");
    commit_file(repo, "docs/README.md", "The two repo. Call `two_start` first.\nIt also runs `two_begin`.\n",
                "name the new start");
    expect_findings(work_folder, repo, "refused docs/README.md:1 name-gone\n");
    free(repo);
}

static void name_only_vendored_not_flagged(const char *work_folder) {
    char *repo = make_repo(work_folder, "vendored", "The vendored repo. It bundles `bundled_start`.\n",
                           "vendor/lib/bundled.h", "int bundled_start(void);\n");
    run_git(repo, "rm", "-q", "vendor/lib/bundled.h", NULL);
    run_git(repo, "commit", "-q", "-m", "drop the bundle");
    expect_findings(work_folder, repo, "");
    free(repo);
}

static void quick_starts_no_process(const char *work_folder) {
    char *repo = make_repo(work_folder, "quick", "The quick repo. Call `quick_start` first.\n", "include/quick.h",
                           "int quick_start(void);\n");
    long before;
    char *actual;
    commit_file(repo, "include/quick.h", "int quick_begin(void);\n", "rename the start");
    before = process_run_count();
    actual = findings(work_folder, repo, 1, "name-gone");
    EXPECT_TEXT(actual, "");
    EXPECT_TRUE(process_run_count() == before);
    free(actual);
    free(repo);
}

int main(int argument_count, char **arguments) {
    static const test_case cases[] = {
        {"name-gone-refused-in-its-repo", name_gone_refused_in_its_repo},
        {"name-gone-only-referenced-refused", name_gone_only_referenced_refused},
        {"name-gone-defined-in-a-c-file-refused", name_gone_defined_in_a_c_file_refused},
        {"unmakeable-index-skips-with-a-reason", unmakeable_index_skips_with_a_reason},
        {"dead-process-folders-swept", dead_process_folders_swept},
        {"index-folder-is-private", index_folder_is_private},
        {"ordinary-words-in-backticks-not-flagged", ordinary_words_in_backticks_not_flagged},
        {"name-gone-path-refused", name_gone_path_refused},
        {"name-still-in-an-unextracted-file-not-flagged", name_still_in_an_unextracted_file_not_flagged},
        {"line-written-after-the-name-went-not-flagged", line_written_after_the_name_went_not_flagged},
        {"uncommitted-line-not-flagged", uncommitted_line_not_flagged},
        {"shallow-clone-skips-name-gone", shallow_clone_skips_name_gone},
        {"quick-starts-no-process", quick_starts_no_process},
        {"fenced-code-not-flagged", fenced_code_not_flagged},
        {"each-line-judged-at-its-own-commit", each_line_judged_at_its_own_commit},
        {"name-only-vendored-not-flagged", name_only_vendored_not_flagged},
    };
    return test_run_named(cases, sizeof cases / sizeof cases[0], argument_count, arguments);
}
