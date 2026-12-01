#include "emit.h"

#include "memory.h"
#include "schema.h"

#include <stdlib.h>
#include <string.h>

struct tarn_emit {
    tarn_store *store;
    sqlite3_stmt **statements;
    sqlite3_stmt *add_content;
    sqlite3_stmt *find_content;
    const char *repo;
    const char *file;
    const char *blob;
    const char *extractor;
    /** The content row of the file being read, 0 until its first fact makes it. */
    long long content;
    size_t unread;
};

tarn_emit *tarn_emit_open(tarn_store *store) {
    tarn_emit *emit = memory_allocate(sizeof *emit);
    memset(emit, 0, sizeof *emit);
    emit->store = store;
    emit->statements = memory_allocate((tarn_fact_kind_count + 1) * sizeof *emit->statements);
    memset(emit->statements, 0, (tarn_fact_kind_count + 1) * sizeof *emit->statements);
    return emit;
}

void tarn_emit_close(tarn_emit *emit) {
    size_t index;
    if (emit == NULL) {
        return;
    }
    for (index = 0; index < tarn_fact_kind_count; index++) {
        sqlite3_finalize(emit->statements[index]);
    }
    sqlite3_finalize(emit->add_content);
    sqlite3_finalize(emit->find_content);
    free(emit->statements);
    free(emit);
}

void tarn_emit_begin(tarn_emit *emit, const char *repo, const char *file, const char *blob, const char *extractor) {
    emit->repo = repo;
    emit->file = file;
    emit->blob = blob;
    emit->extractor = extractor;
    emit->content = 0;
    emit->unread = 0;
}

static sqlite3_stmt *prepared(tarn_emit *emit, sqlite3_stmt **statement, const char *sql) {
    if (*statement == NULL &&
        sqlite3_prepare_v2(tarn_store_database(emit->store), sql, -1, statement, NULL) != SQLITE_OK) {
        sqlite3_finalize(*statement);
        *statement = NULL;
    }
    return *statement;
}

static void bind_source(sqlite3_stmt *statement, const tarn_emit *emit) {
    sqlite3_bind_text(statement, 1, emit->repo, -1, SQLITE_STATIC);
    sqlite3_bind_text(statement, 2, emit->file, -1, SQLITE_STATIC);
    sqlite3_bind_text(statement, 3, emit->blob, -1, SQLITE_STATIC);
}

/** The id of the content row of the file being read, made when it does not exist yet; 0 when the store refused. */
static long long content_id(tarn_emit *emit) {
    sqlite3_stmt *add = prepared(emit, &emit->add_content,
                                 "INSERT OR IGNORE INTO content(repo, file, blob) VALUES (?, ?, ?)");
    sqlite3_stmt *find = prepared(emit, &emit->find_content,
                                  "SELECT id FROM content WHERE repo = ? AND file = ? AND blob = ?");
    if (emit->content != 0 || add == NULL || find == NULL) {
        return emit->content;
    }
    bind_source(add, emit);
    sqlite3_step(add);
    sqlite3_reset(add);
    bind_source(find, emit);
    if (sqlite3_step(find) == SQLITE_ROW) {
        emit->content = sqlite3_column_int64(find, 0);
    }
    sqlite3_reset(find);
    return emit->content;
}

static size_t word_count(const char *columns) {
    size_t count = 0;
    const char *at = columns;
    while (*at != '\0') {
        while (*at == ' ') {
            at++;
        }
        if (*at != '\0') {
            count++;
        }
        while (*at != '\0' && *at != ' ') {
            at++;
        }
    }
    return count;
}

static sqlite3_stmt *prepare_insert(tarn_store *store, const tarn_fact_kind *kind) {
    size_t columns = word_count(kind->columns);
    size_t index;
    sqlite3_stmt *statement = NULL;
    char *names = memory_copy_string(kind->columns);
    char *sql;
    char *placeholders = memory_allocate(3 * columns + 1);
    placeholders[0] = '\0';
    for (index = 0; index < columns; index++) {
        strcat(placeholders, ", ?");
    }
    for (index = 0; names[index] != '\0'; index++) {
        if (names[index] == ' ') {
            names[index] = ',';
        }
    }
    sql = sqlite3_mprintf("INSERT INTO \"fact_%w_data\"(content, line, extractor%s%s) VALUES (?, ?, ?%s)",
                          kind->name, columns > 0 ? ", " : "", names, placeholders);
    if (sqlite3_prepare_v2(tarn_store_database(store), sql, -1, &statement, NULL) != SQLITE_OK) {
        statement = NULL;
    }
    sqlite3_free(sql);
    free(placeholders);
    free(names);
    return statement;
}

static size_t find_kind(const char *kind) {
    size_t index;
    for (index = 0; index < tarn_fact_kind_count; index++) {
        if (strcmp(tarn_fact_kinds[index].kind, kind) == 0) {
            return index;
        }
    }
    return tarn_fact_kind_count;
}

/** Whether name is one of the space-separated words of list. */
static int names_word(const char *list, const char *name) {
    size_t length = strlen(name);
    const char *at = list;
    while ((at = strstr(at, name)) != NULL) {
        if ((at == list || at[-1] == ' ') && (at[length] == '\0' || at[length] == ' ')) {
            return 1;
        }
        at += length;
    }
    return 0;
}

int tarn_emit_fact(tarn_emit *emit, const char *kind, size_t line, const char *const *values) {
    size_t found = find_kind(kind);
    sqlite3_stmt *statement;
    size_t columns;
    size_t index;
    int done;
    if (found == tarn_fact_kind_count || !names_word(tarn_fact_kinds[found].extractor, emit->extractor)) {
        return -1;
    }
    if (emit->statements[found] == NULL) {
        emit->statements[found] = prepare_insert(emit->store, &tarn_fact_kinds[found]);
    }
    statement = emit->statements[found];
    if (statement == NULL || content_id(emit) == 0) {
        return -1;
    }
    columns = word_count(tarn_fact_kinds[found].columns);
    sqlite3_bind_int64(statement, 1, emit->content);
    sqlite3_bind_int64(statement, 2, (long long)line);
    sqlite3_bind_text(statement, 3, emit->extractor, -1, SQLITE_STATIC);
    for (index = 0; index < columns; index++) {
        sqlite3_bind_text(statement, (int)index + 4, values[index], -1, SQLITE_TRANSIENT);
    }
    done = sqlite3_step(statement) == SQLITE_DONE;
    sqlite3_reset(statement);
    sqlite3_clear_bindings(statement);
    return done ? 0 : -1;
}

void tarn_emit_unread(tarn_emit *emit) {
    emit->unread++;
}

size_t tarn_emit_unread_count(const tarn_emit *emit) {
    return emit->unread;
}
