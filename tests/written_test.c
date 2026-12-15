#include "directory.h"
#include "indexer.h"
#include "layout.h"
#include "memory.h"
#include "path.h"
#include "store.h"
#include "test_assert.h"
#include "test_git.h"
#include "written.h"

#include <stdlib.h>

/** One org with one repo `org/repo`, without a remote, read at its local `main`; files are given as path, content. */
typedef struct {
    char *root;
    char *repo;
    char *work;
    tarn_store *store;
} written_fixture;

static void make_repo(const char *work_folder, written_fixture *made, const char *const *files) {
    char *store_path = path_join(work_folder, "cache/index.sqlite");
    size_t index;
    made->root = path_join(work_folder, "root");
    made->repo = path_join(made->root, "org/repo");
    made->work = path_join(work_folder, "work");
    directory_make_all(made->repo);
    directory_make_all(made->work);
    free(git_in(made->repo, "init", "-q", "-b", "main", NULL));
    run_git(made->repo, "config", "core.autocrlf", "false", NULL);
    for (index = 0; files[index] != NULL; index += 2) {
        write_file(made->repo, files[index], files[index + 1]);
    }
    commit_file(made->repo, ".keep", "", "the fixture");
    EXPECT_TRUE(tarn_store_open(store_path, &made->store) == 0);
    free(store_path);
}

static void index_fixture(written_fixture *made) {
    tarn_layout layout;
    tarn_index_options options;
    tarn_index_summary summary;
    options.fetch = 0;
    options.branches = TARN_BRANCHES_REMOTE;
    options.work_folder = made->work;
    EXPECT_TRUE(tarn_layout_read(made->root, &layout) == 0);
    EXPECT_TRUE(tarn_index_root(made->store, &layout, &options, &summary) == 0);
    tarn_layout_free(&layout);
}

static void free_fixture(written_fixture *made) {
    tarn_store_close(made->store);
    free(made->root);
    free(made->repo);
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

static void descent_doc_sections_are_current(const char *work_folder) {
    static const char *const files[] = {
        "docs/guide.md", "# Guide\n\nHow the parts fit.\n\n## Freshness\n\nEvery answer states its fetch time.\n",
        "notes/scratch.md", "# Scratch\n\nA freshness note outside the docs.\n", NULL};
    written_fixture made;
    make_repo(work_folder, &made, files);
    index_fixture(&made);
    expect_answer(made.store,
                  "SELECT section.title || ' ' || tarn_kind || ' ' || line FROM section JOIN section_search ON "
                  "section_search.rowid = section.id WHERE section_search MATCH 'fetch' AND file = 'docs/guide.md'",
                  "Freshness current 5");
    expect_answer(made.store, "SELECT count(*) FROM section WHERE file = 'docs/guide.md'", "2");
    expect_answer(made.store, "SELECT tarn_kind FROM section WHERE file = 'notes/scratch.md'", "other");
    free_fixture(&made);
}

static void records_and_archives_are_kinded(const char *work_folder) {
    static const char *const files[] = {"docs/specs/a-design.md", "# A design\n\nText.\n", "archive/old.md",
                                        "# Old\n\nText.\n", "README.md", "# Repo\n\nText.\n", NULL};
    written_fixture made;
    make_repo(work_folder, &made, files);
    index_fixture(&made);
    expect_answer(made.store, "SELECT tarn_kind FROM section WHERE file = 'docs/specs/a-design.md'", "record");
    expect_answer(made.store, "SELECT tarn_kind FROM section WHERE file = 'archive/old.md'", "archived");
    expect_answer(made.store, "SELECT tarn_kind FROM section WHERE file = 'README.md'", "current");
    free_fixture(&made);
}

static void tasks_yield_state_and_names(const char *work_folder) {
    static const char *const files[] = {
        "TASKS.md",
        "# Queue\n\n## Active\n\n### S-96 Make tarn queryable\n- state: active\n- names `intisy/tarn` and `weivel/core`\n"
        "\n## Done\n\n| id | task | detail |\n|---|---|---|\n| ORG-2 | **Reshape the queue** | moves `intisy/docs` |\n",
        NULL};
    written_fixture made;
    make_repo(work_folder, &made, files);
    index_fixture(&made);
    expect_answer(made.store, "SELECT title || '|' || state || '|' || names FROM task WHERE identifier = 'S-96'",
                  "Make tarn queryable|active|intisy/tarn weivel/core");
    expect_answer(made.store, "SELECT title || '|' || state || '|' || names FROM task WHERE identifier = 'ORG-2'",
                  "Reshape the queue|done|intisy/docs");
    free_fixture(&made);
}

static void faq_yields_targets_not_sections(const char *work_folder) {
    static const char *const files[] = {
        "FAQ.md",
        "# FAQ\n\n## 1. How is a tree found?\n\nAnswered in:\n\n- [the convention](docs/index.md#folders)\n"
        "- [the layout](https://github.com/intisy/tarn/blob/main/src/layout.c)\n",
        NULL};
    written_fixture made;
    make_repo(work_folder, &made, files);
    index_fixture(&made);
    expect_answer(made.store, "SELECT question || '|' || targets FROM faq",
                  "How is a tree found?|docs/index.md\nhttps://github.com/intisy/tarn/blob/main/src/layout.c");
    expect_answer(made.store, "SELECT count(*) FROM section WHERE file = 'FAQ.md'", "0");
    expect_answer(made.store, "SELECT count(*) FROM link WHERE relation = 'answers'", "2");
    free_fixture(&made);
}

static void source_mirror_explains_its_folder(const char *work_folder) {
    static const char *const files[] = {"docs/source/src/net/README.md", "The network layer.\n",
                                        "docs/source/README.md", "The repo root.\n", NULL};
    written_fixture made;
    make_repo(work_folder, &made, files);
    index_fixture(&made);
    expect_answer(made.store, "SELECT target FROM link WHERE relation = 'explains' AND file LIKE '%net/README.md'",
                  "src/net");
    expect_answer(made.store, "SELECT target FROM link WHERE relation = 'explains' AND file = 'docs/source/README.md'",
                  ".");
    free_fixture(&made);
}

static void purpose_is_the_first_sentence(const char *work_folder) {
    static const char *const files[] = {
        "docs/README.md",
        "<!-- a note -->\n# core\n\nThe weivel plugin engine, written in `C.` and built by `make. all` here. More.\n",
        "README.md", "The generated readme says something else.\n", NULL};
    written_fixture made;
    make_repo(work_folder, &made, files);
    index_fixture(&made);
    expect_answer(made.store, "SELECT purpose FROM repo WHERE key = 'org/repo'",
                  "The weivel plugin engine, written in `C.` and built by `make. all` here.");
    free_fixture(&made);
}

static void decisions_yield_revision_and_title(const char *work_folder) {
    static const char *const files[] = {
        "DECISIONS.md",
        "# Decisions\n\n- **2026-11-30 (rev 214)** **Promote by hand** when the merge bot is refused.\n"
        "- **2026-11-29** a line without a revision.\n",
        NULL};
    written_fixture made;
    make_repo(work_folder, &made, files);
    index_fixture(&made);
    expect_answer(made.store, "SELECT group_concat(identifier || '|' || title || '|' || line) FROM decision",
                  "rev 214|Promote by hand|3");
    free_fixture(&made);
}

static void org_tree_purpose_and_to_write(const char *work_folder) {
    static const char *const org_files[] = {"VERSION", "tarn 1\n", "README.md", "The intisy org. It holds tools.\n",
                                            NULL};
    static const char *const skeleton[] = {"docs/README.md", "to write\n", NULL};
    written_fixture made;
    written_fixture skeleton_made;
    char *second = path_join(work_folder, "second");
    make_repo(work_folder, &made, org_files);
    index_fixture(&made);
    expect_answer(made.store, "SELECT purpose FROM repo WHERE key = 'org/repo'", "The intisy org.");
    free_fixture(&made);
    directory_make_all(second);
    make_repo(second, &skeleton_made, skeleton);
    index_fixture(&skeleton_made);
    expect_answer(skeleton_made.store, "SELECT coalesce(purpose, 'no purpose') FROM repo", "no purpose");
    free_fixture(&skeleton_made);
    free(second);
}

static void content_md_is_not_read(const char *work_folder) {
    static const char *const files[] = {"CONTENT.md", "## What this is\n\nA thing.\n", "docs/README.md",
                                        "The real purpose.\n", NULL};
    written_fixture made;
    make_repo(work_folder, &made, files);
    index_fixture(&made);
    expect_answer(made.store, "SELECT count(*) FROM file WHERE path = 'CONTENT.md'", "0");
    expect_answer(made.store, "SELECT count(*) FROM section WHERE file = 'CONTENT.md'", "0");
    free_fixture(&made);
}

static void crlf_bom_and_non_ascii_read_as_plain(const char *work_folder) {
    static const char *const files[] = {
        "docs/\xc3\xbc" "bersicht.md", "\xef\xbb\xbf# Overview\r\n\r\nThe whole picture.\r\n\r\n## Parts\r\n\r\nOne part.\r\n",
        "docs/plain.md", "# Overview\n\nThe whole picture.\n\n## Parts\n\nOne part.\n", NULL};
    written_fixture made;
    make_repo(work_folder, &made, files);
    index_fixture(&made);
    expect_answer(made.store,
                  "SELECT group_concat(title || '=' || body || '@' || line, ';') FROM section WHERE file = "
                  "'docs/\xc3\xbc" "bersicht.md'",
                  "Overview=The whole picture.\n@1;Parts=One part.@5");
    expect_answer(made.store,
                  "SELECT group_concat(title || '=' || body || '@' || line, ';') FROM section WHERE file = "
                  "'docs/plain.md'",
                  "Overview=The whole picture.\n@1;Parts=One part.@5");
    free_fixture(&made);
}

/** `RULES.md` and `CLAUDE.md` are pruned when a rule stops applying, so they are current, not records. */
static void rules_and_claude_are_current(const char *work_folder) {
    static const char *const files[] = {"RULES.md", "# Rules\n\nText.\n", "CLAUDE.md", "# Claude\n\n@RULES.md\n",
                                        "TASKS.md", "# Queue\n\nText.\n", NULL};
    written_fixture made;
    make_repo(work_folder, &made, files);
    index_fixture(&made);
    expect_answer(made.store, "SELECT group_concat(file || ' ' || tarn_kind, ', ') FROM (SELECT * FROM section ORDER BY "
                              "file)",
                  "CLAUDE.md current, RULES.md current, TASKS.md record");
    free_fixture(&made);
}

/** `TRAPS.md` is the on-demand detail behind the rules, pruned like them, so it is current, not a record. */
static void a_traps_file_is_ranked_current_by_the_index(const char *work_folder) {
    static const char *const files[] = {"TRAPS.md", "# Traps\n\nText.\n", "TASKS.md", "# Queue\n\nText.\n", NULL};
    written_fixture made;
    make_repo(work_folder, &made, files);
    index_fixture(&made);
    expect_answer(made.store, "SELECT group_concat(file || ' ' || tarn_kind, ', ') FROM (SELECT * FROM section ORDER BY "
                              "file)",
                  "TASKS.md record, TRAPS.md current");
    free_fixture(&made);
}

/** A record whose status line says it is superseded is kinded so, linked to the replacement its line names. */
static void superseded_record_names_its_replacement(const char *work_folder) {
    static const char *const files[] = {
        "specs/old-design.md", "# Old\n\n> **Superseded** 2026-11-01 by `new-design.md`.\n\n## Part\n\nText.\n",
        "specs/other-design.md", "# Other\n\nStatus: **superseded** by [the new one](new-design.md).\n",
        "specs/new-design.md", "# New\n\nStatus: approved. It supersedes `old-design.md`.\n", NULL};
    written_fixture made;
    make_repo(work_folder, &made, files);
    index_fixture(&made);
    expect_answer(made.store, "SELECT group_concat(row, ', ') FROM (SELECT DISTINCT file || ' ' || tarn_kind AS row "
                              "FROM section ORDER BY file)",
                  "specs/new-design.md record, specs/old-design.md superseded, specs/other-design.md superseded");
    expect_answer(made.store, "SELECT group_concat(file || ' ' || target, ', ') FROM (SELECT * FROM link WHERE "
                              "relation = 'superseded-by' ORDER BY file)",
                  "specs/old-design.md specs/new-design.md, specs/other-design.md specs/new-design.md");
    free_fixture(&made);
}

/** A link in an FAQ entry's `Today` half is the measurement's provenance: a plain link, never an answer target. */
static void faq_today_links_are_provenance(const char *work_folder) {
    static const char *const files[] = {
        "FAQ.md",
        "# FAQ\n\n## 1. Where is it?\n\n**Intended.** In [the guide](guide.md).\n\n**Today, measured 2026-11-30** "
        "from [the record](records/run.md):\n\n- and [the log](records/log.md)\n\n## 2. Next?\n\nIn [next](next.md).\n",
        NULL};
    written_fixture made;
    make_repo(work_folder, &made, files);
    index_fixture(&made);
    expect_answer(made.store, "SELECT group_concat(question || '|' || targets, '; ') FROM (SELECT * FROM faq ORDER BY "
                              "line)",
                  "Where is it?|guide.md; Next?|next.md");
    expect_answer(made.store, "SELECT group_concat(target, ' ') FROM (SELECT * FROM link WHERE relation = 'links-to' "
                              "ORDER BY line)",
                  "records/run.md records/log.md");
    free_fixture(&made);
}

static const test_case cases[] = {
    {"descent-doc-sections-are-current", descent_doc_sections_are_current},
    {"records-and-archives-are-kinded", records_and_archives_are_kinded},
    {"tasks-yield-state-and-names", tasks_yield_state_and_names},
    {"faq-yields-targets-not-sections", faq_yields_targets_not_sections},
    {"source-mirror-explains-its-folder", source_mirror_explains_its_folder},
    {"purpose-is-the-first-sentence", purpose_is_the_first_sentence},
    {"decisions-yield-revision-and-title", decisions_yield_revision_and_title},
    {"org-tree-purpose-and-to-write", org_tree_purpose_and_to_write},
    {"content-md-is-not-read", content_md_is_not_read},
    {"crlf-bom-and-non-ascii-read-as-plain", crlf_bom_and_non_ascii_read_as_plain},
    {"rules-and-claude-are-current", rules_and_claude_are_current},
    {"a-traps-file-is-ranked-current-by-the-index", a_traps_file_is_ranked_current_by_the_index},
    {"superseded-record-names-its-replacement", superseded_record_names_its_replacement},
    {"faq-today-links-are-provenance", faq_today_links_are_provenance},
};

int main(int argument_count, char **arguments) {
    return test_run_named(cases, sizeof cases / sizeof cases[0], argument_count, arguments);
}
