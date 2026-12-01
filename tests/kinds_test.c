#include "emit.h"
#include "extractor.h"
#include "memory.h"
#include "path.h"
#include "schema.h"
#include "store.h"
#include "test_assert.h"

#include <stdlib.h>
#include <string.h>

static tarn_store *open_store(const char *work_folder) {
    char *path = path_join(work_folder, "cache/index.sqlite");
    tarn_store *store = NULL;
    EXPECT_TRUE(tarn_store_open(path, &store) == 0);
    free(path);
    return store;
}

static long long count_rows(tarn_store *store, const char *sql) {
    sqlite3_stmt *query = NULL;
    long long count = -1;
    if (sqlite3_prepare_v2(tarn_store_database(store), sql, -1, &query, NULL) == SQLITE_OK &&
        sqlite3_step(query) == SQLITE_ROW) {
        count = sqlite3_column_int64(query, 0);
    }
    sqlite3_finalize(query);
    return count;
}

static void unknown_kind_refused(const char *work_folder) {
    tarn_store *store = open_store(work_folder);
    tarn_emit *emit = tarn_emit_open(store);
    const char *values[1] = {"anything"};
    EXPECT_TRUE(emit != NULL);
    tarn_emit_begin(emit, "org/app", "notes.txt", "0123456789abcdef0123456789abcdef01234567", "test");
    EXPECT_TRUE(tarn_emit_fact(emit, "no-such-kind", 1, values) == -1);
    tarn_emit_close(emit);
    tarn_store_close(store);
}

static void kind_refused_from_an_extractor_it_does_not_name(const char *work_folder) {
    tarn_store *store = open_store(work_folder);
    tarn_emit *emit = tarn_emit_open(store);
    const char *values[3] = {"merge.yml", "main", ""};
    tarn_emit_begin(emit, "org/app", "CMakeLists.txt", "0123456789abcdef0123456789abcdef01234567", "cmake");
    EXPECT_TRUE(tarn_emit_fact(emit, "calls-workflow", 1, values) == -1);
    tarn_emit_begin(emit, "org/app", ".github/workflows/ci.yml", "0123456789abcdef0123456789abcdef01234567",
                    "workflow");
    EXPECT_TRUE(tarn_emit_fact(emit, "calls-workflow", 1, values) == 0);
    EXPECT_TRUE(count_rows(store, "SELECT count(*) FROM fact_calls_workflow") == 1);
    tarn_emit_close(emit);
    tarn_store_close(store);
}

static void unread_counted_per_source(const char *work_folder) {
    tarn_store *store = open_store(work_folder);
    tarn_emit *emit = tarn_emit_open(store);
    tarn_emit_begin(emit, "org/app", "a.txt", "0123456789abcdef0123456789abcdef01234567", "test");
    tarn_emit_unread(emit);
    tarn_emit_unread(emit);
    EXPECT_TRUE(tarn_emit_unread_count(emit) == 2);
    tarn_emit_begin(emit, "org/app", "b.txt", "0123456789abcdef0123456789abcdef01234568", "test");
    EXPECT_TRUE(tarn_emit_unread_count(emit) == 0);
    tarn_emit_close(emit);
    tarn_store_close(store);
}

/** Every kind names an extractor the registry holds, so no kind is a table nothing fills. */
static void every_kind_has_its_extractor(const char *work_folder) {
    size_t kind;
    (void)work_folder;
    for (kind = 0; kind < tarn_fact_kind_count; kind++) {
        size_t index;
        int found = 0;
        const char *list = tarn_fact_kinds[kind].extractor;
        for (index = 0; index < tarn_extractor_count; index++) {
            const char *name = tarn_extractors[index]->name;
            const char *at = strstr(list, name);
            found |= at != NULL && (at == list || at[-1] == ' ') && (at[strlen(name)] == '\0' || at[strlen(name)] == ' ');
        }
        if (!found) {
            fprintf(stderr, "the kind %s names the extractor %s, which does not exist\n", tarn_fact_kinds[kind].kind,
                    tarn_fact_kinds[kind].extractor);
        }
        EXPECT_TRUE(found);
    }
}

static void fact_tables_keyed_by_content(const char *work_folder) {
    tarn_store *store = open_store(work_folder);
    size_t kind;
    for (kind = 0; kind < tarn_fact_kind_count; kind++) {
        char *sql = sqlite3_mprintf("SELECT count(*) FROM pragma_table_info('fact_%q') WHERE name IN ('repo', 'file', "
                                    "'blob', 'line', 'extractor')",
                                    tarn_fact_kinds[kind].name);
        EXPECT_TRUE(count_rows(store, sql) == 5);
        sqlite3_free(sql);
    }
    tarn_store_close(store);
}

/** A posting kind interns its names and keys its rows by name and content without a row id, posting a name once. */
static void postings_interned_and_keyed_by_name(const char *work_folder) {
    tarn_store *store = open_store(work_folder);
    tarn_emit *emit = tarn_emit_open(store);
    const char *values[1] = {"engine_run"};
    tarn_emit_begin(emit, "org/app", "a.c", "0123456789abcdef0123456789abcdef01234567", "identifiers");
    EXPECT_TRUE(tarn_emit_fact(emit, "references", 3, values) == 0);
    EXPECT_TRUE(tarn_emit_fact(emit, "references", 9, values) == 0);
    tarn_emit_begin(emit, "org/app", "b.c", "0123456789abcdef0123456789abcdef01234568", "identifiers");
    EXPECT_TRUE(tarn_emit_fact(emit, "references", 4, values) == 0);
    EXPECT_TRUE(count_rows(store, "SELECT count(*) FROM fact_references WHERE identifier = 'engine_run' AND extractor = "
                                  "'identifiers'") == 2);
    EXPECT_TRUE(count_rows(store, "SELECT line FROM fact_references WHERE file = 'a.c'") == 3);
    EXPECT_TRUE(count_rows(store, "SELECT count(*) FROM name WHERE text = 'engine_run'") == 1);
    EXPECT_TRUE(count_rows(store, "SELECT count(*) FROM sqlite_master WHERE name = 'fact_references_data' AND sql LIKE "
                                  "'%WITHOUT ROWID%'") == 1);
    EXPECT_TRUE(count_rows(store, "SELECT count(*) FROM pragma_table_info('fact_references_data')") == 3);
    tarn_emit_close(emit);
    tarn_store_close(store);
}

/** A kind one extractor alone emits stores no extractor; its view names it all the same. */
static void implied_extractor_not_stored(const char *work_folder) {
    tarn_store *store = open_store(work_folder);
    size_t kind;
    for (kind = 0; kind < tarn_fact_kind_count; kind++) {
        char *sql = sqlite3_mprintf("SELECT count(*) FROM pragma_table_info('fact_%q_data') WHERE name = 'extractor'",
                                    tarn_fact_kinds[kind].name);
        EXPECT_TRUE(count_rows(store, sql) == (strchr(tarn_fact_kinds[kind].extractor, ' ') != NULL));
        sqlite3_free(sql);
    }
    tarn_store_close(store);
}

static const test_case cases[] = {
    {"postings-interned-and-keyed-by-name", postings_interned_and_keyed_by_name},
    {"implied-extractor-not-stored", implied_extractor_not_stored},
    {"unknown-kind-refused", unknown_kind_refused},
    {"kind-refused-from-an-extractor-it-does-not-name", kind_refused_from_an_extractor_it_does_not_name},
    {"unread-counted-per-source", unread_counted_per_source},
    {"every-kind-has-its-extractor", every_kind_has_its_extractor},
    {"fact-tables-keyed-by-content", fact_tables_keyed_by_content},
};

int main(int argument_count, char **arguments) {
    return test_run_named(cases, sizeof cases / sizeof cases[0], argument_count, arguments);
}
