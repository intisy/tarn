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
    sqlite3_stmt *add_name;
    sqlite3_stmt *find_name;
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
    sqlite3_finalize(emit->add_name);
    sqlite3_finalize(emit->find_name);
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

/** The id of name in the `name` table, added when it is not there yet; 0 when the store refused. */
static long long name_id(tarn_emit *emit, const char *name) {
    sqlite3_stmt *find = prepared(emit, &emit->find_name, "SELECT id FROM name WHERE text = ?");
    sqlite3_stmt *add = prepared(emit, &emit->add_name, "INSERT INTO name(text) VALUES (?)");
    long long id = 0;
    if (find == NULL || add == NULL || name == NULL) {
        return 0;
    }
    sqlite3_bind_text(find, 1, name, -1, SQLITE_STATIC);
    if (sqlite3_step(find) == SQLITE_ROW) {
        id = sqlite3_column_int64(find, 0);
    }
    sqlite3_reset(find);
    if (id == 0) {
        sqlite3_bind_text(add, 1, name, -1, SQLITE_STATIC);
        if (sqlite3_step(add) == SQLITE_DONE) {
            id = sqlite3_last_insert_rowid(tarn_store_database(emit->store));
        }
        sqlite3_reset(add);
    }
    return id;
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

/**
 * The insert of one fact of kind: a posting's name id, content and line, ignored when the name is posted for that
 * content already; any other kind's content, line, extractor unless it is implied, and own columns.
 */
static sqlite3_stmt *prepare_insert(tarn_store *store, const tarn_fact_kind *kind) {
    size_t columns = word_count(kind->columns);
    size_t index;
    sqlite3_stmt *statement = NULL;
    char *names = memory_copy_string(kind->columns);
    char *sql;
    char *placeholders = memory_allocate(3 * columns + 1);
    int extractor = !tarn_fact_kind_has_one_extractor(kind);
    placeholders[0] = '\0';
    for (index = 0; index < columns; index++) {
        strcat(placeholders, ", ?");
    }
    for (index = 0; names[index] != '\0'; index++) {
        if (names[index] == ' ') {
            names[index] = ',';
        }
    }
    if (kind->posting) {
        sql = sqlite3_mprintf("INSERT OR IGNORE INTO \"fact_%w_data\"(\"%w\", content, line) VALUES (?, ?, ?)",
                              kind->name, kind->columns);
    } else {
        sql = sqlite3_mprintf("INSERT INTO \"fact_%w_data\"(content, line%s%s%s) VALUES (?, ?%s%s)", kind->name,
                              extractor ? ", extractor" : "", columns > 0 ? ", " : "", names, extractor ? ", ?" : "",
                              placeholders);
    }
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
    int position = 1;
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
    if (tarn_fact_kinds[found].posting) {
        long long name = name_id(emit, values[0]);
        if (name == 0) {
            return -1;
        }
        sqlite3_bind_int64(statement, position++, name);
        columns = 0;
    }
    sqlite3_bind_int64(statement, position++, emit->content);
    sqlite3_bind_int64(statement, position++, (long long)line);
    if (!tarn_fact_kinds[found].posting && !tarn_fact_kind_has_one_extractor(&tarn_fact_kinds[found])) {
        sqlite3_bind_text(statement, position++, emit->extractor, -1, SQLITE_STATIC);
    }
    for (index = 0; index < columns; index++) {
        sqlite3_bind_text(statement, position++, values[index], -1, SQLITE_TRANSIENT);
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
