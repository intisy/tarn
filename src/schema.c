#include "schema.h"

#include "memory.h"
#include "sqlite3.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TARN_KIND(name, kind, extractor, columns) {#name, kind, extractor, columns, 0},
#define TARN_POSTING_KIND(name, kind, extractor, columns) {#name, kind, extractor, columns, 1},
const tarn_fact_kind tarn_fact_kinds[] = {
#include "kinds.def"
    {NULL, NULL, NULL, NULL, 0}};
#undef TARN_KIND
#undef TARN_POSTING_KIND

const size_t tarn_fact_kind_count = sizeof tarn_fact_kinds / sizeof tarn_fact_kinds[0] - 1;

const char *const tarn_repo_tables[] = {"repo", "location", "branch_read", "file",       "section", "link",
                                        "task", "decision", "faq",         "unreadable", "language", NULL};

const char *const tarn_content_tables[] = {"section", "link", "task", "decision", "faq", NULL};

static const char fixed_tables[] =
    "CREATE TABLE meta(key TEXT PRIMARY KEY, value TEXT);\n"
    "CREATE TABLE org(key TEXT PRIMARY KEY, name TEXT, kind TEXT, reason TEXT, parent TEXT);\n"
    "CREATE TABLE repo(key TEXT PRIMARY KEY, name TEXT, org TEXT, parent TEXT, root_commit TEXT, host TEXT,\n"
    "  account TEXT, remote_name TEXT, remote_url TEXT, account_differs INTEGER DEFAULT 0, dirty INTEGER DEFAULT 0, follows_tarn TEXT,\n"
    "  purpose TEXT, indexed_at INTEGER, vendored INTEGER DEFAULT 0, empty INTEGER DEFAULT 0, index_time INTEGER,\n"
    "  failed_refs TEXT);\n"
    "CREATE TABLE location(repo TEXT, path TEXT, PRIMARY KEY(repo, path));\n"
    "CREATE TABLE branch_read(repo TEXT, role TEXT, branch TEXT, ref TEXT, commit_id TEXT, source TEXT,\n"
    "  ahead INTEGER DEFAULT 0, fetched_at INTEGER, PRIMARY KEY(repo, role));\n"
    "CREATE TABLE file(repo TEXT, role TEXT, path TEXT, blob TEXT, tarn_kind TEXT, first_line TEXT, purpose TEXT,\n"
    "  PRIMARY KEY(repo, role, path));\n"
    "CREATE INDEX file_by_content ON file(repo, path, blob);\n"
    "CREATE TABLE unreadable(repo TEXT, role TEXT, object TEXT, PRIMARY KEY(repo, role, object));\n"
    "CREATE TABLE language(repo TEXT, role TEXT, language TEXT, files INTEGER, PRIMARY KEY(repo, role, language));\n"
    "CREATE TABLE section(id INTEGER PRIMARY KEY, repo TEXT, file TEXT, blob TEXT, line INTEGER, title TEXT,\n"
    "  body TEXT, tarn_kind TEXT);\n"
    "CREATE INDEX section_by_content ON section(repo, file, blob);\n"
    "CREATE VIRTUAL TABLE section_search USING fts5(title, body, content = 'section', content_rowid = 'id',\n"
    "  detail = 'column', tokenize = 'porter unicode61');\n"
    "CREATE TRIGGER section_added AFTER INSERT ON section BEGIN\n"
    "  INSERT INTO section_search(rowid, title, body) VALUES (new.id, new.title, new.body); END;\n"
    "CREATE TRIGGER section_removed AFTER DELETE ON section BEGIN\n"
    "  INSERT INTO section_search(section_search, rowid, title, body) VALUES ('delete', old.id, old.title, old.body);\n"
    "  END;\n"
    "CREATE TABLE link(repo TEXT, file TEXT, blob TEXT, line INTEGER, target TEXT, relation TEXT);\n"
    "CREATE INDEX link_by_content ON link(repo, file, blob);\n"
    "CREATE INDEX link_by_target ON link(target);\n"
    "CREATE TABLE task(repo TEXT, file TEXT, blob TEXT, line INTEGER, identifier TEXT, title TEXT, state TEXT,\n"
    "  names TEXT);\n"
    "CREATE INDEX task_by_content ON task(repo, file, blob);\n"
    "CREATE TABLE decision(repo TEXT, file TEXT, blob TEXT, line INTEGER, identifier TEXT, title TEXT);\n"
    "CREATE INDEX decision_by_content ON decision(repo, file, blob);\n"
    "CREATE TABLE faq(repo TEXT, file TEXT, blob TEXT, line INTEGER, question TEXT, targets TEXT);\n"
    "CREATE INDEX faq_by_content ON faq(repo, file, blob);\n"
    "CREATE TABLE gap(asked_at INTEGER, question TEXT, scope TEXT);\n"
    "CREATE TABLE content(id INTEGER PRIMARY KEY, repo TEXT, file TEXT, blob TEXT, UNIQUE(repo, file, blob));\n"
    "CREATE TABLE name(id INTEGER PRIMARY KEY, text TEXT UNIQUE);\n"
    "CREATE TABLE host_listing(host TEXT, account TEXT, listed_at INTEGER, status TEXT, PRIMARY KEY(host, account));\n"
    "CREATE TABLE host_repo(host TEXT, account TEXT, name TEXT, private INTEGER, archived INTEGER, default_branch TEXT,\n"
    "  follows_tarn TEXT, purpose TEXT, PRIMARY KEY(host, account, name));\n";

int tarn_fact_kind_has_one_extractor(const tarn_fact_kind *kind) {
    return strchr(kind->extractor, ' ') == NULL;
}

static void append(char **script, size_t *length, const char *text) {
    size_t added = strlen(text);
    *script = memory_resize(*script, *length + added + 1);
    memcpy(*script + *length, text, added + 1);
    *length += added;
}

static void append_kind_columns(char **script, size_t *length, const char *columns) {
    const char *start = columns;
    while (*start != '\0') {
        const char *end = strchr(start, ' ');
        size_t word = end == NULL ? strlen(start) : (size_t)(end - start);
        if (word > 0) {
            char *column = memory_copy_bytes(start, word);
            append(script, length, ", ");
            append(script, length, column);
            append(script, length, " TEXT");
            free(column);
        }
        start += word;
        while (*start == ' ') {
            start++;
        }
    }
}

/** The view's select list of the kind's own columns: `, d.<column>` for each. */
static void append_view_columns(char **script, size_t *length, const char *columns) {
    const char *start = columns;
    while (*start != '\0') {
        size_t word = strcspn(start, " ");
        if (word > 0) {
            char *column = memory_copy_bytes(start, word);
            append(script, length, ", d.");
            append(script, length, column);
            free(column);
        }
        start += word;
        while (*start == ' ') {
            start++;
        }
    }
}

/** The view's extractor: the stored column, or the one extractor's name as a literal when it alone emits the kind. */
static char *view_extractor(const tarn_fact_kind *kind) {
    return tarn_fact_kind_has_one_extractor(kind) ? sqlite3_mprintf("'%q' AS extractor", kind->extractor)
                                                  : sqlite3_mprintf("d.extractor AS extractor");
}

/**
 * A posting kind's rows hold the id of their name in `name`, keyed by name and content without a row id, and its view
 * reads the name back.
 * @implNote Measured on the real tree's identifier index: 115.6 MB with a text column, a row id and two indexes, 56.1 MB
 * this way, and inserts about 30% faster.
 */
static void append_posting_table(char **script, size_t *length, const tarn_fact_kind *kind) {
    char *extractor = view_extractor(kind);
    char *part = sqlite3_mprintf("CREATE TABLE fact_%s_data(%s INTEGER, content INTEGER, line INTEGER, PRIMARY KEY(%s, "
                                 "content)) WITHOUT ROWID;\nCREATE INDEX fact_%s_by_content ON fact_%s_data(content);\n"
                                 "CREATE VIEW fact_%s AS SELECT c.repo AS repo, c.file AS file, c.blob AS blob, d.line AS "
                                 "line, %s, n.text AS %s FROM fact_%s_data d JOIN content c ON c.id = d.content JOIN name "
                                 "n ON n.id = d.%s;\n",
                                 kind->name, kind->columns, kind->columns, kind->name, kind->name, kind->name, extractor,
                                 kind->columns, kind->name, kind->columns);
    append(script, length, part);
    sqlite3_free(part);
    sqlite3_free(extractor);
}

/**
 * A kind's rows live in `fact_<name>_data`, each pointing at its content by id, and the view `fact_<name>` reads them
 * with the repo, file and blob of that content.
 * @implNote Keeping the repo, file and blob on every row made the identifier index 600 MB on the real tree, against
 * 115 MB with the content id, since a file posts hundreds of names.
 */
static void append_fact_table(char **script, size_t *length, const tarn_fact_kind *kind) {
    char *first;
    char *part;
    char *extractor;
    if (kind->posting) {
        append_posting_table(script, length, kind);
        return;
    }
    first = memory_copy_bytes(kind->columns, strcspn(kind->columns, " "));
    extractor = view_extractor(kind);
    part = sqlite3_mprintf("CREATE TABLE fact_%s_data(content INTEGER, line INTEGER%s", kind->name,
                           tarn_fact_kind_has_one_extractor(kind) ? "" : ", extractor TEXT");
    append(script, length, part);
    sqlite3_free(part);
    append_kind_columns(script, length, kind->columns);
    part = sqlite3_mprintf(");\nCREATE INDEX fact_%s_by_content ON fact_%s_data(content);\n", kind->name, kind->name);
    append(script, length, part);
    sqlite3_free(part);
    if (first[0] != '\0') {
        part = sqlite3_mprintf("CREATE INDEX fact_%s_by_object ON fact_%s_data(%s);\n", kind->name, kind->name, first);
        append(script, length, part);
        sqlite3_free(part);
    }
    part = sqlite3_mprintf("CREATE VIEW fact_%s AS SELECT c.repo AS repo, c.file AS file, c.blob AS blob, d.line AS line, "
                           "%s",
                           kind->name, extractor);
    append(script, length, part);
    sqlite3_free(part);
    append_view_columns(script, length, kind->columns);
    part = sqlite3_mprintf(" FROM fact_%s_data d JOIN content c ON c.id = d.content;\n", kind->name);
    append(script, length, part);
    sqlite3_free(part);
    sqlite3_free(extractor);
    free(first);
}

char *tarn_schema_script(void) {
    char *script = memory_copy_string(fixed_tables);
    size_t length = strlen(script);
    size_t index;
    for (index = 0; index < tarn_fact_kind_count; index++) {
        append_fact_table(&script, &length, &tarn_fact_kinds[index]);
    }
    return script;
}

char *tarn_schema_digest(void) {
    char *script = tarn_schema_script();
    unsigned long long hash = 1469598103934665603ULL;
    const unsigned char *byte;
    char *digest = memory_allocate(17);
    char readers[32];
    snprintf(readers, sizeof readers, "readers %d\n", TARN_READERS);
    for (byte = (const unsigned char *)readers; *byte != '\0'; byte++) {
        hash ^= *byte;
        hash *= 1099511628211ULL;
    }
    for (byte = (const unsigned char *)script; *byte != '\0'; byte++) {
        hash ^= *byte;
        hash *= 1099511628211ULL;
    }
    snprintf(digest, 17, "%016llx", hash);
    free(script);
    return digest;
}
