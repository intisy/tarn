#include "command.h"
#include "languages.h"
#include "memory.h"
#include "pattern.h"
#include "rank.h"
#include "reading.h"
#include "references.h"
#include "shapes.h"
#include "target.h"
#include "text.h"
#include "history.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static const char usage[] = "usage: tarn ask \"<words>\" [--json] [--limit <n>] [--tests] [--all | --org <org> | "
                            "--repo <repo>] [--branch development|default]\n";

#define DEFAULT_LIMIT 10
#define MOST_SHARED_NAME 3

typedef enum {
    ANSWER_FACTS,
    ANSWER_FILES,
    ANSWER_WHO_WRITES,
    ANSWER_REFERENCES,
    ANSWER_TASKS,
    ANSWER_PINS,
    ANSWER_PINNED_BY,
    ANSWER_EXPLAINS,
    ANSWER_CHANGED,
    ANSWER_READS_ENV
} shape_answer;

/** What a shape needs the words to name before it can be read: nothing, a path or place, or an indexed entity. */
typedef enum {
    NEEDS_NOTHING,
    NEEDS_OBJECT,
    NEEDS_WRITTEN_OBJECT,
    NEEDS_ENTITY,
    NEEDS_REPO,
    NEEDS_REPO_OR_ORG,
    NEEDS_REPO_OR_OBJECT,
    NEEDS_SYMBOL
} shape_needs;

/**
 * A shape the words can be read as: its name, which typed as the first word selects it, the words that select it, any
 * of each group, the fact kind it reads, how it answers and what it needs named.
 */
typedef struct {
    const char *name;
    const char *const *first;
    const char *const *second;
    const char *fact_kind;
    shape_answer answer;
    shape_needs needs;
} ask_shape;

static const char *const writing[] = {"write", "writes", "writing", "written", "wrote", NULL};
static const char *const reading_words[] = {"read", "reads", "reading", NULL};
static const char *const files[] = {"file", "files", "path", "paths", NULL};
static const char *const calling[] = {"call", "calls", "calling", "called", "caller", "callers", NULL};
static const char *const workflows[] = {"workflow", "workflows", ".yml", NULL};
static const char *const pinning[] = {"pin", "pins", "pinned", "pinning", NULL};
static const char *const tasks_words[] = {"task", "tasks", "queue", "queues", "open", "blocked", "active",
                                          "pending", NULL};
static const char *const queue_words[] = {"queue", "queues", "open", "blocked", "active", "pending", NULL};
static const char *const using_words[] = {"use",        "uses",       "using",       "used",      "consume",
                                          "consumes",   "consuming",  "consumer",    "consumers", "reference",
                                          "references", "referencing", "mention",    "mentions",  NULL};

static const char *const changing[] = {"changed", "history", NULL};
static const char *const explaining[] = {"explain",  "explains",   "explained", "explaining", "documents",
                                         "documented", "describes", "described", NULL};
static const char *const asking_the_subject[] = {"does", "do", "did", NULL};
static const char *const secret_words[] = {"secret",      "secrets",  "variable", "variables", "env",
                                           "token",       "tokens",   "key",      "keys",      "credential",
                                           "credentials", "password", "passwords", NULL};
static const char *const passing[] = {"pass",  "passes", "passed",  "passing", "read",     "reads",     "reading",
                                      "use",   "uses",   "using",   "used",    "consume",  "consumes",  "need",
                                      "needs", "take",   "takes",   "receive", "receives", "provide",   "provides",
                                      NULL};
static const char *const explaining_words[] = {"how", "why", NULL};
/** The parts of a variable's name that say what kind of value it holds, not whose: they name no variable alone. */
/**
 * Names so ordinary in English that a word of a question is read as a repo of that name only when the question also
 * gives the repo's key or org, or writes the name as code: "the host" means a host, not `spisor/archive/host`.
 */
static const char *const ordinary_names[] = {
    "host",     "library", "core",    "back",     "docs",    "records",   "interface", "runtime", "engine",
    "workflows", "standard", "dashboard", "loader", "proxy",  "app",       "apps",      "api",     "cli",
    "common",   "shared",  "tools",   "utils",    "server",  "client",    "web",       "site",    "data",
    "config",   "plugin",  "plugins", "test",     "tests",   "build",     "main",      "kit",     "lib",
    "examples", "scripts", "assets",  "templates", "archive", "source",   "store",     "home",    "notes",
    "parts",    "tool",    "game",    "bot",      "mods",    "website",   "backend",   "frontend", NULL};

static const char *const generic_parts[] = {"token", "key", "secret", "api", "id", "account", "password", "var",
                                            "env", "url", "name", NULL};

static const ask_shape shapes[] = {
    {"reads-env", secret_words, passing, "reads-env", ANSWER_READS_ENV, NEEDS_NOTHING},
    {"who-writes", writing, NULL, "writes-file", ANSWER_WHO_WRITES, NEEDS_WRITTEN_OBJECT},
    {"files written", writing, files, "writes-file", ANSWER_FILES, NEEDS_NOTHING},
    {"files read", reading_words, files, "reads-file", ANSWER_FILES, NEEDS_NOTHING},
    {"who-calls", calling, workflows, "calls-workflow", ANSWER_FACTS, NEEDS_NOTHING},
    {"who-calls", calling, NULL, "references", ANSWER_REFERENCES, NEEDS_SYMBOL},
    {"changed", changing, NULL, NULL, ANSWER_CHANGED, NEEDS_ENTITY},
    {"explains", explaining, NULL, NULL, ANSWER_EXPLAINS, NEEDS_ENTITY},
    {"uses", using_words, NULL, "references", ANSWER_REFERENCES, NEEDS_SYMBOL},
    {"pinned-by", NULL, NULL, "pins", ANSWER_PINNED_BY, NEEDS_REPO},
    {"pins", pinning, NULL, "pins", ANSWER_PINS, NEEDS_REPO_OR_OBJECT},
    {"tasks", tasks_words, NULL, NULL, ANSWER_TASKS, NEEDS_REPO_OR_ORG},
};

#define SHAPE_COUNT (sizeof shapes / sizeof shapes[0])

typedef struct {
    string_list words;
    string_list terms;
    string_list repos;
    string_list orgs;
    const ask_shape *shape;
    int what_is;
    const char *question;
    /** The entity a shape needing one is about, found among the words; kind TARGET_ORG with no key when none is. */
    tarn_target entity;
    int has_entity;
    /** The word after `since`, NULL when the words hold none. */
    const char *since;
    /** The variable the question names in capitals, NULL when it names none. */
    char *variable;
    /** The variables in scope the question's words name by their distinctive parts, best first. */
    string_list variables;
    /** Each name several repos share that neither identity nor the question's org decided, with its candidates. */
    string_list ambiguous;
    /** Why the words were read as the shape: the cue that made it unmistakable, NULL when none did. */
    char *cue;
    /** The shape the words' verbs fit when no unmistakable cue let ask run it, NULL when none fits. */
    const ask_shape *suggested;
} ask_reading;

/** The question's words in lower case, with dots, slashes and hyphens kept so names such as `merge.yml` survive. */
static void split_words(const char *question, string_list *words) {
    const unsigned char *at = (const unsigned char *)question;
    string_list_init(words);
    while (*at != '\0') {
        char word[128];
        size_t length = 0;
        while (*at != '\0' && !(isalnum(*at) || *at >= 0x80 || *at == '.' || *at == '_')) {
            at++;
        }
        while (*at != '\0' && (isalnum(*at) || *at >= 0x80 || strchr("._/-", *at) != NULL)) {
            if (length + 1 < sizeof word) {
                word[length++] = (char)tolower(*at);
            }
            at++;
        }
        while (length > 0 && strchr(".-/", word[length - 1]) != NULL) {
            length--;
        }
        word[length] = '\0';
        if (length > 0) {
            string_list_push(words, word);
        }
    }
}

/** The index of the first word in the group, a word ending in a group member starting with `.` included, or count. */
static size_t first_of(const string_list *words, const char *const *group) {
    size_t word;
    size_t index;
    for (word = 0; word < words->count; word++) {
        const char *candidate = words->items[word];
        size_t length = strlen(candidate);
        for (index = 0; group[index] != NULL; index++) {
            size_t wanted = strlen(group[index]);
            if (strcmp(candidate, group[index]) == 0 ||
                (group[index][0] == '.' && length > wanted && strcmp(candidate + length - wanted, group[index]) == 0)) {
                return word;
            }
        }
    }
    return words->count;
}

static int has_any(const string_list *words, const char *const *group) {
    return group == NULL || first_of(words, group) < words->count;
}

/** The word naming the object a shape is asked about, one holding a dot or a slash such as `merge.yml`, or `?`. */
static const char *shape_object(const ask_reading *reading) {
    size_t index;
    for (index = 0; index < reading->words.count; index++) {
        const char *word = reading->words.items[index];
        if (strchr(word, '.') != NULL || strchr(word, '/') != NULL) {
            return word;
        }
    }
    return "?";
}

/** Whether the length bytes at text equal word, ignoring ASCII case. */
static int starts_ignoring_case(const char *text, const char *word, size_t length) {
    size_t index;
    for (index = 0; index < length; index++) {
        if (text[index] == '\0' || tolower((unsigned char)text[index]) != tolower((unsigned char)word[index])) {
            return 0;
        }
    }
    return 1;
}

/** A word as the question spells it, since the words are lower case and paths and identifiers keep their case. */
static char *spelt_as_asked(const char *question, const char *word) {
    size_t length = strlen(word);
    const char *at;
    for (at = question; *at != '\0'; at++) {
        if (starts_ignoring_case(at, word, length)) {
            return memory_copy_bytes(at, length);
        }
    }
    return memory_copy_string(word);
}

/** The index of the first word naming the key, as the key itself or as its last part, or the word count. */
static size_t word_naming(const string_list *words, const char *key) {
    const char *slash = strrchr(key, '/');
    const char *name = slash != NULL ? slash + 1 : key;
    size_t index;
    for (index = 0; index < words->count; index++) {
        if (text_equal_ignoring_case(words->items[index], key) || text_equal_ignoring_case(words->items[index], name)) {
            return index;
        }
    }
    return words->count;
}

/**
 * The entity the words are about: the first word holding a slash that names an indexed repo, folder, file or org,
 * else the first repo named, else the first org named.
 */
static int find_entity(read_context *context, ask_reading *reading) {
    size_t index;
    for (index = 0; index < reading->words.count; index++) {
        if (strchr(reading->words.items[index], '/') != NULL) {
            char *name = spelt_as_asked(reading->question, reading->words.items[index]);
            int found = tarn_target_find(context, name, &reading->entity) == 0;
            free(name);
            if (found) {
                return 1;
            }
            tarn_target_free(&reading->entity);
        }
    }
    if (reading->repos.count > 0) {
        return tarn_target_find(context, reading->repos.items[0], &reading->entity) == 0;
    }
    if (reading->orgs.count > 0) {
        return tarn_target_find(context, reading->orgs.items[0], &reading->entity) == 0;
    }
    return 0;
}

/**
 * Whether pin words ask who pins the repo named rather than what it pins: `pinned by`, or the repo named after the pin
 * word with no `does` asking about the repo as the subject.
 */
static int asks_pinned_by(const ask_reading *reading) {
    size_t pin = first_of(&reading->words, pinning);
    if (pin + 1 < reading->words.count && strcmp(reading->words.items[pin], "pinned") == 0 &&
        strcmp(reading->words.items[pin + 1], "by") == 0) {
        return 1;
    }
    return reading->repos.count > 0 && word_naming(&reading->words, reading->repos.items[0]) > pin &&
           !has_any(&reading->words, asking_the_subject);
}

static char *symbol_asked(const char *question, const ask_reading *reading, const char *const *group);
static int is_question_word(const char *word);

/**
 * Whether the question writes a name as code: in backticks or quotes, or spelt with an underscore, a digit or a
 * capital after its first letter (`runtime_state_path`, `processRun`).
 */
static int written_as_code(const char *question, const char *name) {
    size_t length = strlen(name);
    const char *at = strstr(question, name);
    size_t index;
    for (index = 0; index < length; index++) {
        if (name[index] == '_' || isdigit((unsigned char)name[index]) ||
            (index > 0 && isupper((unsigned char)name[index]))) {
            return 1;
        }
    }
    while (at != NULL) {
        char before = at > question ? at[-1] : ' ';
        char after = at[length];
        if (strchr("`'\"", before) != NULL && before == after) {
            return 1;
        }
        at = strstr(at + 1, name);
    }
    return 0;
}

/** Whether a name, or a name holding it as an underscore-separated part, is posted by some code file. */
static int symbol_is_posted(read_context *context, const char *symbol) {
    sqlite3_stmt *query = read_prepare(context, "SELECT 1 FROM name WHERE text = ?1 OR text GLOB ?1 || '_*' OR text GLOB "
                                                "'*_' || ?1 OR text GLOB '*_' || ?1 || '_*' LIMIT 1");
    int posted;
    sqlite3_bind_text(query, 1, symbol, -1, SQLITE_STATIC);
    posted = query != NULL && sqlite3_step(query) == SQLITE_ROW;
    sqlite3_finalize(query);
    return posted;
}

/** Whether the shape's words are followed by a name written as code that some file posts. */
static int names_a_symbol(read_context *context, const ask_reading *reading, const ask_shape *shape) {
    char *symbol = symbol_asked(reading->question, reading, shape->first);
    int named = symbol != NULL && written_as_code(reading->question, symbol) && symbol_is_posted(context, symbol);
    free(symbol);
    return named;
}

/** Whether a `writes-file` fact in scope has the object word in its target. */
static int object_is_written(read_context *context, const ask_reading *reading) {
    const char *object = shape_object(reading);
    sqlite3_stmt *query;
    char *spelt;
    int found;
    if (strcmp(object, "?") == 0) {
        return 0;
    }
    spelt = spelt_as_asked(reading->question, object);
    query = read_prepare(context, "SELECT 1 FROM fact_writes_file f JOIN scope_file c ON c.repo = f.repo AND c.file = "
                                  "f.file AND c.blob = f.blob WHERE instr(f.target, ?1) > 0 LIMIT 1");
    sqlite3_bind_text(query, 1, spelt, -1, SQLITE_STATIC);
    found = query != NULL && sqlite3_step(query) == SQLITE_ROW;
    sqlite3_finalize(query);
    free(spelt);
    return found;
}

static int needs_met(read_context *context, ask_reading *reading, const ask_shape *shape) {
    if (shape->needs == NEEDS_OBJECT) {
        return strcmp(shape_object(reading), "?") != 0;
    }
    if (shape->needs == NEEDS_WRITTEN_OBJECT) {
        return object_is_written(context, reading);
    }
    if (shape->needs == NEEDS_SYMBOL) {
        return names_a_symbol(context, reading, shape);
    }
    if (shape->needs == NEEDS_REPO_OR_OBJECT) {
        return reading->repos.count > 0 || strcmp(shape_object(reading), "?") != 0;
    }
    if (shape->needs == NEEDS_REPO) {
        return reading->repos.count > 0;
    }
    if (shape->needs == NEEDS_REPO_OR_ORG) {
        return reading->repos.count > 0 || reading->orgs.count > 0;
    }
    if (shape->needs == NEEDS_ENTITY) {
        if (reading->has_entity == 0) {
            reading->has_entity = find_entity(context, reading) ? 1 : -1;
        }
        return reading->has_entity == 1;
    }
    return 1;
}

static const ask_shape *shape_answering(shape_answer answer) {
    size_t index;
    for (index = 0; index < SHAPE_COUNT; index++) {
        if (shapes[index].answer == answer) {
            return &shapes[index];
        }
    }
    return NULL;
}

/**
 * The variable a question names, spelt as asked: the first word of capitals, digits and underscores, not part of a path or file name, three characters
 * or more and holding a capital, such as `CLOUDFLARE_API_TOKEN`; NULL when there is none.
 */
static int is_path_character(char character) {
    return isalnum((unsigned char)character) || character == '.' || character == '/' || character == '-';
}

static char *variable_asked(const char *question) {
    const char *at = question;
    while (*at != '\0') {
        size_t length = 0;
        int capital = 0;
        while ((at[length] >= 'A' && at[length] <= 'Z') || (at[length] >= '0' && at[length] <= '9') || at[length] == '_') {
            capital |= at[length] >= 'A' && at[length] <= 'Z';
            length++;
        }
        if (length >= 3 && capital && (at == question || !is_path_character(at[-1])) &&
            !is_path_character(at[length])) {
            return memory_copy_bytes(at, length);
        }
        at += length > 0 ? length : 1;
    }
    return NULL;
}

/**
 * Whether the question names, beyond the words that pick a shape, an exact subject one could look up: a variable in
 * capitals, a variable named by its distinctive parts, or a word holding a slash or a dot that names a file, path or
 * workflow.
 */
static int names_exact_subject(const ask_reading *reading) {
    return reading->variable != NULL || reading->variables.count > 0 || strcmp(shape_object(reading), "?") != 0;
}

static char *formatted(const char *format, const char *value);

/** Whether the words open with the shape's name, word by word, as `files written` is typed. */
static int typed_first(const string_list *words, const char *name) {
    size_t index = 0;
    const char *at = name;
    while (*at != '\0') {
        size_t length = strcspn(at, " ");
        if (index >= words->count || strlen(words->items[index]) != length ||
            strncmp(words->items[index], at, length) != 0) {
            return 0;
        }
        index++;
        at += length + (at[length] == ' ');
    }
    return 1;
}

/**
 * What makes a question's subject unmistakable, as a sentence, or NULL: a repo's whole key, or a name written as code
 * (in backticks or quotes, an identifier's spelling, or a file or path with a dot or a slash). A plain word that happens
 * to be a repo's name, an org's name or a part of a variable's name is not one: read as a shape it gave confident wrong
 * facts (spisor rev 305).
 */
static char *unmistakable_cue(const ask_reading *reading) {
    size_t index;
    size_t repo;
    for (index = 0; index < reading->words.count; index++) {
        const char *word = reading->words.items[index];
        char *spelt = spelt_as_asked(reading->question, word);
        char *cue = NULL;
        for (repo = 0; strchr(word, '/') != NULL && cue == NULL && repo < reading->repos.count; repo++) {
            size_t length = strlen(reading->repos.items[repo]);
            if (starts_ignoring_case(word, reading->repos.items[repo], length) &&
                (word[length] == '\0' || word[length] == '/')) {
                cue = formatted("the repo key %s", spelt);
            }
        }
        if (cue == NULL && written_as_code(reading->question, spelt)) {
            cue = formatted("%s written as code", spelt);
        } else if (cue == NULL && (strchr(word, '.') != NULL || strchr(word, '/') != NULL)) {
            cue = formatted("the file or path %s", spelt);
        }
        free(spelt);
        if (cue != NULL) {
            return cue;
        }
    }
    return NULL;
}

static char *formatted(const char *format, const char *value) {
    char *made = sqlite3_mprintf(format, value);
    char *copy = memory_copy_string(made);
    sqlite3_free(made);
    return copy;
}

/**
 * A shape typed by its name as the first word; else none for a how or why question that names no exact subject, whose
 * answer is a section and never a list of facts; else the first shape whose words the question holds and whose
 * subject it names, run only when an unmistakable cue names that subject and otherwise left as the suggestion.
 */
static const ask_shape *fitting_shape(read_context *context, ask_reading *reading);

static const ask_shape *choose_shape(read_context *context, ask_reading *reading) {
    size_t index;
    const ask_shape *fitting;
    for (index = 0; reading->words.count > 0 && index < SHAPE_COUNT; index++) {
        if (typed_first(&reading->words, shapes[index].name) && needs_met(context, reading, &shapes[index])) {
            reading->cue = formatted("the shape %s typed first", shapes[index].name);
            return &shapes[index];
        }
    }
    fitting = fitting_shape(context, reading);
    if (fitting == NULL) {
        return NULL;
    }
    reading->cue = unmistakable_cue(reading);
    if (reading->cue == NULL) {
        reading->suggested = fitting;
        return NULL;
    }
    return fitting;
}

static const ask_shape *fitting_shape(read_context *context, ask_reading *reading) {
    size_t index;
    if (has_any(&reading->words, explaining_words) && !names_exact_subject(reading)) {
        return NULL;
    }
    if (has_any(&reading->words, passing) && (reading->variable != NULL || reading->variables.count > 0)) {
        return shape_answering(ANSWER_READS_ENV);
    }
    for (index = 0; index < SHAPE_COUNT; index++) {
        if (shapes[index].first != NULL && has_any(&reading->words, shapes[index].first) &&
            has_any(&reading->words, shapes[index].second) && needs_met(context, reading, &shapes[index])) {
            if (shapes[index].answer == ANSWER_PINS && reading->repos.count > 0 && asks_pinned_by(reading)) {
                return shape_answering(ANSWER_PINNED_BY);
            }
            return &shapes[index];
        }
    }
    return NULL;
}

/** The word after `since`, which `changed` reads as a day or a commit. */
static const char *since_word(const string_list *words) {
    size_t index;
    for (index = 0; index + 1 < words->count; index++) {
        if (strcmp(words->items[index], "since") == 0) {
            return words->items[index + 1];
        }
    }
    return NULL;
}

static int is_generic_part(const char *part) {
    size_t index;
    for (index = 0; generic_parts[index] != NULL; index++) {
        if (strcmp(generic_parts[index], part) == 0) {
            return 1;
        }
    }
    return 0;
}

/**
 * The variables in scope whose distinctive parts the words name: each variable is split at its underscores, a part
 * that only says what kind of value it is (`token`, `key`) names nothing alone, and the variables naming the most
 * distinctive parts, then the most parts of any kind, are kept.
 */
static void find_variables(read_context *context, ask_reading *reading) {
    sqlite3_stmt *query = read_prepare(context, "SELECT DISTINCT f.variable FROM fact_reads_env f JOIN scope_file c ON "
                                                "c.repo = f.repo AND c.file = f.file AND c.blob = f.blob ORDER BY "
                                                "f.variable");
    size_t best_distinctive = 0;
    size_t best_total = 0;
    while (query != NULL && sqlite3_step(query) == SQLITE_ROW) {
        const char *variable = (const char *)sqlite3_column_text(query, 0);
        size_t distinctive = 0;
        size_t total = 0;
        const char *at = variable;
        while (*at != '\0') {
            size_t length = strcspn(at, "_");
            char part[64];
            size_t index;
            if (length > 0 && length < sizeof part) {
                for (index = 0; index < length; index++) {
                    part[index] = (char)tolower((unsigned char)at[index]);
                }
                part[length] = '\0';
                if (string_list_contains(&reading->words, part)) {
                    total++;
                    distinctive += !is_generic_part(part);
                }
            }
            at += length + (at[length] == '_');
        }
        if (distinctive == 0 || distinctive < best_distinctive ||
            (distinctive == best_distinctive && total < best_total)) {
            continue;
        }
        if (distinctive > best_distinctive || total > best_total) {
            string_list_free(&reading->variables);
            string_list_init(&reading->variables);
            best_distinctive = distinctive;
            best_total = total;
        }
        string_list_push(&reading->variables, variable);
    }
    sqlite3_finalize(query);
}

/** Whether some `reads-env` fact in scope names the variable. */
static int variable_is_read(read_context *context, const char *variable) {
    sqlite3_stmt *query = read_prepare(context, "SELECT 1 FROM fact_reads_env f JOIN scope_file c ON c.repo = f.repo AND "
                                                "c.file = f.file AND c.blob = f.blob WHERE f.variable = ?1 LIMIT 1");
    int read;
    sqlite3_bind_text(query, 1, variable, -1, SQLITE_STATIC);
    read = query != NULL && sqlite3_step(query) == SQLITE_ROW;
    sqlite3_finalize(query);
    return read;
}

/** The repo's org and account, into new strings the caller frees, either NULL when the index has none. */
static void repo_owner(read_context *context, const char *repo, char **org, char **account) {
    sqlite3_stmt *query = read_prepare(context, "SELECT org, account FROM repo WHERE key = ?");
    *org = NULL;
    *account = NULL;
    sqlite3_bind_text(query, 1, repo, -1, SQLITE_STATIC);
    if (query != NULL && sqlite3_step(query) == SQLITE_ROW) {
        if (sqlite3_column_text(query, 0) != NULL) {
            *org = memory_copy_string((const char *)sqlite3_column_text(query, 0));
        }
        if (sqlite3_column_text(query, 1) != NULL) {
            *account = memory_copy_string((const char *)sqlite3_column_text(query, 1));
        }
    }
    sqlite3_finalize(query);
}

/** Whether a repo belongs to an org the question names: its org is that org or under it, or its account is named so. */
static int in_named_org(read_context *context, const ask_reading *reading, const char *repo) {
    char *org;
    char *account;
    size_t index;
    int inside = 0;
    repo_owner(context, repo, &org, &account);
    for (index = 0; !inside && index < reading->orgs.count; index++) {
        const char *named = reading->orgs.items[index];
        const char *slash = strrchr(named, '/');
        size_t length = strlen(named);
        inside = (org != NULL && strncmp(org, named, length) == 0 && (org[length] == '\0' || org[length] == '/')) ||
                 (account != NULL && text_equal_ignoring_case(account, slash != NULL ? slash + 1 : named));
    }
    free(org);
    free(account);
    return inside;
}

static int is_ordinary_name(const char *name) {
    size_t index;
    for (index = 0; ordinary_names[index] != NULL; index++) {
        if (text_equal_ignoring_case(ordinary_names[index], name)) {
            return 1;
        }
    }
    return 0;
}

static const char *last_part(const char *key);

/**
 * Keeps a repo named only by an ordinary word when the question also gives its key, names its org, or writes the
 * name as code.
 */
static void drop_ordinary_names(read_context *context, ask_reading *reading) {
    string_list kept;
    size_t index;
    string_list_init(&kept);
    for (index = 0; index < reading->repos.count; index++) {
        const char *key = reading->repos.items[index];
        const char *name = last_part(key);
        if (!is_ordinary_name(name) || string_list_contains(&reading->words, key) ||
            in_named_org(context, reading, key) || written_as_code(reading->question, name)) {
            string_list_push(&kept, key);
        }
    }
    string_list_free(&reading->repos);
    reading->repos = kept;
}

static const char *last_part(const char *key) {
    const char *slash = strrchr(key, '/');
    return slash != NULL ? slash + 1 : key;
}

/**
 * Settles each name several named repos share: a repo the question names by its whole key wins, else the one repo of
 * an org the question names; when neither decides, none of them is kept and the name goes to `ambiguous` with its
 * candidates, so no shape answers for a repo the question did not pick.
 */
static void settle_shared_names(read_context *context, ask_reading *reading) {
    string_list kept;
    size_t index;
    string_list_init(&kept);
    string_list_init(&reading->ambiguous);
    for (index = 0; index < reading->repos.count; index++) {
        const char *key = reading->repos.items[index];
        string_list sharing;
        size_t other;
        size_t exact = 0;
        size_t owned = 0;
        const char *chosen = NULL;
        string_list_init(&sharing);
        for (other = 0; other < reading->repos.count; other++) {
            if (text_equal_ignoring_case(last_part(reading->repos.items[other]), last_part(key))) {
                string_list_push(&sharing, reading->repos.items[other]);
            }
        }
        for (other = 0; sharing.count > 1 && other < sharing.count; other++) {
            if (string_list_contains(&reading->words, sharing.items[other])) {
                exact++;
                chosen = sharing.items[other];
            }
        }
        if (sharing.count > 1 && exact != 1) {
            chosen = NULL;
            for (other = 0; other < sharing.count; other++) {
                if (in_named_org(context, reading, sharing.items[other])) {
                    owned++;
                    chosen = sharing.items[other];
                }
            }
            if (owned != 1) {
                chosen = NULL;
            }
        }
        if (sharing.count == 1 || (chosen != NULL && strcmp(chosen, key) == 0)) {
            if (!string_list_contains(&kept, key)) {
                string_list_push(&kept, key);
            }
        } else if (chosen == NULL) {
            char *candidates = sqlite3_mprintf("%s", sharing.items[0]);
            char *entry;
            for (other = 1; other < sharing.count; other++) {
                char *longer = sqlite3_mprintf("%s, %s", candidates, sharing.items[other]);
                sqlite3_free(candidates);
                candidates = longer;
            }
            entry = sqlite3_mprintf("%s (%s)", last_part(key), candidates);
            if (!string_list_contains(&reading->ambiguous, entry)) {
                string_list_push(&reading->ambiguous, entry);
            }
            sqlite3_free(entry);
            sqlite3_free(candidates);
        }
        string_list_free(&sharing);
    }
    string_list_free(&reading->repos);
    reading->repos = kept;
}

/**
 * A key counts as named when a word of the question is the key itself, or is its last part, ignoring case, when that
 * part has 3 letters or more and at most MOST_SHARED_NAME entities share it: `docs` names no repo on a tree where every
 * org has one.
 */
static void find_named(read_context *context, const char *sql, const string_list *words, string_list *found) {
    sqlite3_stmt *query = read_prepare(context, sql);
    string_list_init(found);
    while (query != NULL && sqlite3_step(query) == SQLITE_ROW) {
        const char *key = (const char *)sqlite3_column_text(query, 0);
        const char *name = (const char *)sqlite3_column_text(query, 1);
        int shared = sqlite3_column_int(query, 2) > MOST_SHARED_NAME;
        char lowered[256];
        size_t index;
        for (index = 0; name[index] != '\0' && index + 1 < sizeof lowered; index++) {
            lowered[index] = (char)tolower((unsigned char)name[index]);
        }
        lowered[index] = '\0';
        if (((strlen(lowered) >= 3 && !shared && string_list_contains(words, lowered)) ||
             string_list_contains(words, key)) &&
            !string_list_contains(found, key)) {
            string_list_push(found, key);
        }
    }
    sqlite3_finalize(query);
}

static void read_question(read_context *context, const char *question, ask_reading *reading) {
    memset(reading, 0, sizeof *reading);
    reading->question = question;
    split_words(question, &reading->words);
    tarn_rank_terms(question, &reading->terms);
    find_named(context,
               "SELECT r.key, r.name, (SELECT count(*) FROM repo o WHERE lower(o.name) = lower(r.name)) FROM repo r "
               "JOIN scope_read s ON s.repo = r.key ORDER BY r.key",
               &reading->words, &reading->repos);
    find_named(context,
               "SELECT key, name, (SELECT count(*) FROM org o WHERE lower(o.name) = lower(org.name)) FROM org WHERE "
               "kind IN ('org', 'sub-org') ORDER BY key",
               &reading->words, &reading->orgs);
    drop_ordinary_names(context, reading);
    settle_shared_names(context, reading);
    reading->since = since_word(&reading->words);
    reading->variable = variable_asked(question);
    if (reading->variable != NULL && !variable_is_read(context, reading->variable)) {
        free(reading->variable);
        reading->variable = NULL;
    }
    string_list_init(&reading->variables);
    if (has_any(&reading->words, secret_words)) {
        find_variables(context, reading);
    }
    reading->shape = choose_shape(context, reading);
    reading->what_is = reading->shape == NULL && reading->repos.count > 0 && reading->words.count >= 2 &&
                       strcmp(reading->words.items[0], "what") == 0 &&
                       (strcmp(reading->words.items[1], "is") == 0 || strcmp(reading->words.items[1], "'s") == 0);
}

static void free_reading(ask_reading *reading) {
    free(reading->cue);
    free(reading->variable);
    string_list_free(&reading->variables);
    string_list_free(&reading->ambiguous);
    tarn_target_free(&reading->entity);
    string_list_free(&reading->words);
    string_list_free(&reading->terms);
    string_list_free(&reading->repos);
    string_list_free(&reading->orgs);
}

static char *joined_list(const string_list *list, const char *separator) {
    size_t total = 1;
    size_t index;
    char *text;
    for (index = 0; index < list->count; index++) {
        total += strlen(list->items[index]) + strlen(separator);
    }
    text = memory_allocate(total);
    text[0] = '\0';
    for (index = 0; index < list->count; index++) {
        if (index > 0) {
            strcat(text, separator);
        }
        strcat(text, list->items[index]);
    }
    return text;
}

/** The first of a list, NULL when it is empty. */
static const char *first_item(const string_list *list) {
    return list->count > 0 ? list->items[0] : NULL;
}

static const char *object_or_null(const ask_reading *reading) {
    const char *object = shape_object(reading);
    return strcmp(object, "?") != 0 ? object : NULL;
}

/** What a shape is asked about, as a caller would type it after the shape's name; NULL for a shape asked of nothing. */
static char *shape_subject(const ask_reading *reading, const ask_shape *shape) {
    const char *subject = NULL;
    if (shape->needs == NEEDS_ENTITY && reading->has_entity == 1) {
        return reading->entity.path != NULL ? formatted("%s", reading->entity.key) : memory_copy_string(reading->entity.key);
    }
    if (shape->needs == NEEDS_SYMBOL) {
        return symbol_asked(reading->question, reading, shape->first);
    }
    if (shape->needs == NEEDS_REPO) {
        subject = first_item(&reading->repos);
    } else if (shape->needs == NEEDS_REPO_OR_ORG) {
        subject = first_item(&reading->repos) != NULL ? first_item(&reading->repos) : first_item(&reading->orgs);
    } else if (shape->needs == NEEDS_REPO_OR_OBJECT) {
        subject = first_item(&reading->repos) != NULL ? first_item(&reading->repos) : object_or_null(reading);
    } else if (shape->answer == ANSWER_READS_ENV) {
        subject = reading->variable != NULL ? reading->variable : first_item(&reading->variables);
    } else if (shape->needs != NEEDS_NOTHING || shape->answer == ANSWER_FACTS) {
        subject = object_or_null(reading);
    }
    return subject != NULL ? memory_copy_string(subject) : NULL;
}

/** The command a caller can type to ask exactly this, which ask runs as the shape it names. */
static char *typed_command(const ask_reading *reading, const ask_shape *shape) {
    char *subject = shape_subject(reading, shape);
    char *path = shape->needs == NEEDS_ENTITY && reading->has_entity == 1 ? reading->entity.path : NULL;
    const char *since = shape->answer == ANSWER_CHANGED ? reading->since : NULL;
    char *made = sqlite3_mprintf("tarn ask \"%s%s%s%s%s%s%s\"", shape->name, subject != NULL ? " " : "",
                                 subject != NULL ? subject : "", path != NULL ? "/" : "", path != NULL ? path : "",
                                 since != NULL ? " since " : "", since != NULL ? since : "");
    char *copy = memory_copy_string(made);
    sqlite3_free(made);
    free(subject);
    return copy;
}

/**
 * How the question was routed, and the exact command a caller can type instead: a shape runs only on a cue that leaves
 * no doubt, so a question whose verbs fit a shape without one is answered from sections and names the shape to type.
 */
static void add_routing(answer_item *item, const ask_reading *reading) {
    const ask_shape *shape = reading->shape != NULL ? reading->shape : reading->suggested;
    char *instead = shape != NULL ? typed_command(reading, shape)
                    : reading->what_is ? formatted("tarn ask \"what-is %s\"", first_item(&reading->repos))
                                       : NULL;
    char *text;
    if (reading->shape != NULL && reading->cue != NULL) {
        text = sqlite3_mprintf("by %s", reading->cue);
        answer_add_shown(item, "cue", reading->cue, text);
        sqlite3_free(text);
    } else if (reading->suggested != NULL) {
        answer_add_shown(item, "cue", "none", "unrouted: no repo key or name written as code names the subject");
    }
    text = sqlite3_mprintf("instead %s", instead != NULL ? instead : "none: no typed shape fits these words");
    answer_add_shown(item, "instead", instead != NULL ? instead : "", text);
    sqlite3_free(text);
    free(instead);
}

static void add_reading_item(read_context *context, const ask_reading *reading) {
    answer_item *item = answer_add_item(&context->answer, "read as", 0);
    const char *shape = reading->shape != NULL ? reading->shape->name : reading->what_is ? "what-is" : "sections";
    char *terms = joined_list(&reading->terms, " ");
    char *named = joined_list(&reading->repos, ", ");
    char *orgs = joined_list(&reading->orgs, ", ");
    char *text;
    answer_add_text(item, "shape", shape, ANSWER_SHOW_VALUE);
    text = sqlite3_mprintf("words %s", terms[0] != '\0' ? terms : "(none)");
    answer_add_shown(item, "words", terms, text);
    sqlite3_free(text);
    if (named[0] != '\0') {
        text = sqlite3_mprintf("names %s", named);
        answer_add_shown(item, "repos", named, text);
        sqlite3_free(text);
    }
    if (orgs[0] != '\0') {
        text = sqlite3_mprintf("orgs %s", orgs);
        answer_add_shown(item, "orgs", orgs, text);
        sqlite3_free(text);
    }
    if (reading->ambiguous.count > 0) {
        char *ambiguous = joined_list(&reading->ambiguous, "; ");
        text = sqlite3_mprintf("ambiguous %s", ambiguous);
        answer_add_shown(item, "ambiguous", ambiguous, text);
        sqlite3_free(text);
        free(ambiguous);
    }
    if (reading->shape != NULL && reading->shape->needs == NEEDS_ENTITY) {
        char *entity = reading->entity.path != NULL ? sqlite3_mprintf("%s/%s", reading->entity.key, reading->entity.path)
                                                    : sqlite3_mprintf("%s", reading->entity.key);
        text = sqlite3_mprintf("about %s", entity);
        answer_add_shown(item, "about", entity, text);
        sqlite3_free(text);
        sqlite3_free(entity);
    }
    if (reading->shape != NULL && reading->shape->answer == ANSWER_CHANGED && reading->since != NULL) {
        text = sqlite3_mprintf("since %s", reading->since);
        answer_add_shown(item, "since", reading->since, text);
        sqlite3_free(text);
    }
    add_routing(item, reading);
    free(terms);
    free(named);
    free(orgs);
}

static int answer_tasks(read_context *context, const ask_reading *reading) {
    size_t index;
    int answered = 0;
    for (index = 0; index < reading->repos.count; index++) {
        sqlite3_stmt *tasks = read_tasks_naming(context, reading->repos.items[index], 0);
        while (tasks != NULL && sqlite3_step(tasks) == SQLITE_ROW) {
            answer_item *item = answer_add_item(&context->answer, "task", 0);
            char *where = sqlite3_mprintf("%s/%s:%lld", (const char *)sqlite3_column_text(tasks, 3),
                                          (const char *)sqlite3_column_text(tasks, 4), sqlite3_column_int64(tasks, 5));
            answer_add_text(item, "identifier", (const char *)sqlite3_column_text(tasks, 0), ANSWER_SHOW_VALUE);
            answer_add_text(item, "state", (const char *)sqlite3_column_text(tasks, 1), ANSWER_SHOW_VALUE);
            answer_add_text(item, "title", (const char *)sqlite3_column_text(tasks, 2), ANSWER_SHOW_VALUE);
            answer_add_text(item, "names", reading->repos.items[index], ANSWER_SHOW_HIDDEN);
            answer_add_text(item, "at", where, ANSWER_SHOW_VALUE);
            sqlite3_free(where);
            answered = 1;
        }
        sqlite3_finalize(tasks);
    }
    return answered;
}

static int answer_what_is(read_context *context, const ask_reading *reading) {
    sqlite3_stmt *query = read_prepare(context, "SELECT purpose FROM repo WHERE key = ?");
    size_t index;
    for (index = 0; index < reading->repos.count; index++) {
        answer_item *item = answer_add_item(&context->answer, "purpose", 0);
        const char *purpose;
        sqlite3_reset(query);
        sqlite3_bind_text(query, 1, reading->repos.items[index], -1, SQLITE_STATIC);
        purpose = query != NULL && sqlite3_step(query) == SQLITE_ROW ? (const char *)sqlite3_column_text(query, 0)
                                                                     : NULL;
        answer_add_text(item, "repo", reading->repos.items[index], ANSWER_SHOW_VALUE);
        read_add_purpose(item, "text", purpose);
    }
    sqlite3_finalize(query);
    return reading->repos.count > 0;
}

/** Whether a file lies under a folder named `test`, `tests` or `testing`, so what it writes only a test writes. */
static int is_test_path(const char *file) {
    static const char *const folders[] = {"test/", "tests/", "testing/"};
    size_t index;
    for (index = 0; index < sizeof folders / sizeof folders[0]; index++) {
        const char *found = strstr(file, folders[index]);
        while (found != NULL) {
            if (found == file || found[-1] == '/') {
                return 1;
            }
            found = strstr(found + 1, folders[index]);
        }
    }
    return 0;
}

/** The sites of one target: the repos that touch it with their site counts, and their orgs, both as text. */
typedef struct {
    string_list repos;
    string_list orgs;
    size_t sites;
} file_side;

static void side_init(file_side *side) {
    string_list_init(&side->repos);
    string_list_init(&side->orgs);
    side->sites = 0;
}

static void side_free(file_side *side) {
    string_list_free(&side->repos);
    string_list_free(&side->orgs);
}

static void side_add(file_side *side, const char *repo, const char *org) {
    if (!string_list_contains(&side->repos, repo)) {
        string_list_push(&side->repos, repo);
    }
    if (org != NULL && !string_list_contains(&side->orgs, org)) {
        string_list_push(&side->orgs, org);
    }
    side->sites++;
}

/** Adds `<name>` as `<verb> <repos> (<n> sites; orgs <orgs>)`, nothing when no site touches the target. */
static void add_side_field(answer_item *item, const char *name, const char *verb, const file_side *side) {
    char *repos;
    char *orgs;
    char *text;
    if (side->sites == 0) {
        return;
    }
    repos = joined_list(&side->repos, ", ");
    orgs = joined_list(&side->orgs, ", ");
    text = sqlite3_mprintf("%s %s (%lld %s; %s %s)", verb, repos, (long long)side->sites,
                           side->sites == 1 ? "site" : "sites", side->orgs.count == 1 ? "org" : "orgs", orgs);
    answer_add_shown(item, name, repos, text);
    sqlite3_free(text);
    free(repos);
    free(orgs);
}

/** Every site of a kind in scope touching target, test files left out unless asked for, into side. */
static void collect_side(read_context *context, const char *table, const char *target, file_side *side) {
    char *sql = sqlite3_mprintf("SELECT f.repo, f.file, r.org FROM \"%w\" f JOIN scope_file c ON c.repo = f.repo AND "
                                "c.file = f.file AND c.blob = f.blob JOIN repo r ON r.key = f.repo WHERE f.target = ?1 "
                                "AND f.resolution <> 'computed' ORDER BY f.repo, f.file, f.line",
                                table);
    sqlite3_stmt *query = read_prepare(context, sql);
    sqlite3_free(sql);
    sqlite3_bind_text(query, 1, target, -1, SQLITE_STATIC);
    while (query != NULL && sqlite3_step(query) == SQLITE_ROW) {
        if (context->options.tests || !is_test_path((const char *)sqlite3_column_text(query, 1))) {
            side_add(side, (const char *)sqlite3_column_text(query, 0), (const char *)sqlite3_column_text(query, 2));
        }
    }
    sqlite3_finalize(query);
}

static void add_site_items(read_context *context, const char *table, const char *target) {
    char *sql = sqlite3_mprintf("SELECT f.repo, f.file, f.line, f.via FROM \"%w\" f JOIN scope_file c ON c.repo = "
                                "f.repo AND c.file = f.file AND c.blob = f.blob WHERE f.target = ?1 AND f.resolution <> "
                                "'computed' ORDER BY f.repo, f.file, f.line",
                                table);
    sqlite3_stmt *query = read_prepare(context, sql);
    sqlite3_free(sql);
    sqlite3_bind_text(query, 1, target, -1, SQLITE_STATIC);
    while (query != NULL && sqlite3_step(query) == SQLITE_ROW) {
        const char *file = (const char *)sqlite3_column_text(query, 1);
        const char *via = (const char *)sqlite3_column_text(query, 3);
        answer_item *item;
        char *where;
        if (!context->options.tests && is_test_path(file)) {
            continue;
        }
        item = answer_add_item(&context->answer, "site", 2);
        where = sqlite3_mprintf("%s/%s:%lld", (const char *)sqlite3_column_text(query, 0), file,
                                sqlite3_column_int64(query, 2));
        answer_add_text(item, "at", where, ANSWER_SHOW_VALUE);
        if (via != NULL && via[0] != '\0') {
            char *text = sqlite3_mprintf("via %s", via);
            answer_add_shown(item, "via", via, text);
            sqlite3_free(text);
        }
        sqlite3_free(where);
    }
    sqlite3_finalize(query);
}

/** One resolved target: who writes it and who reads it, then each of the shape's sites. */
static void add_exact_group(read_context *context, const char *table, const char *target) {
    answer_item *item = answer_add_item(&context->answer, "target", 1);
    file_side writers;
    file_side readers;
    side_init(&writers);
    side_init(&readers);
    collect_side(context, "fact_writes_file", target, &writers);
    collect_side(context, "fact_reads_file", target, &readers);
    answer_add_text(item, "target", target, ANSWER_SHOW_VALUE);
    answer_add_text(item, "resolution", "exact", ANSWER_SHOW_VALUE);
    add_side_field(item, "written_by", "written by", &writers);
    add_side_field(item, "read_by", "read by", &readers);
    side_free(&writers);
    side_free(&readers);
    add_site_items(context, table, target);
}

/** A computed site is a group of its own: where it is and the expression, never guessed and never dropped. */
static void add_computed_group(read_context *context, sqlite3_stmt *row) {
    answer_item *item = answer_add_item(&context->answer, "target", 1);
    char *where = sqlite3_mprintf("%s/%s:%lld", (const char *)sqlite3_column_text(row, 0),
                                  (const char *)sqlite3_column_text(row, 1), sqlite3_column_int64(row, 2));
    char *repo = sqlite3_mprintf("by %s (org %s)", (const char *)sqlite3_column_text(row, 0),
                                 sqlite3_column_text(row, 4) != NULL ? (const char *)sqlite3_column_text(row, 4) : "none");
    read_add_fact_object(item, (const char *)sqlite3_column_text(row, 3), "computed", where);
    answer_add_shown(item, "repo", (const char *)sqlite3_column_text(row, 0), repo);
    sqlite3_free(where);
    sqlite3_free(repo);
}

/** Each language in scope with no sink table, and the repos holding code in it, as `not extracted (<language>)`. */
static void add_not_extracted(read_context *context) {
    sqlite3_stmt *query = read_prepare(context, "SELECT l.language, group_concat(l.repo, ', ') FROM (SELECT DISTINCT "
                                                "g.language, g.repo FROM language g JOIN scope_read s ON s.repo = g.repo "
                                                "AND s.role = g.role WHERE g.language <> ?1 ORDER BY g.repo) l GROUP BY "
                                                "l.language ORDER BY l.language");
    sqlite3_bind_text(query, 1, TARN_LANGUAGE_WITH_SINKS, -1, SQLITE_STATIC);
    while (query != NULL && sqlite3_step(query) == SQLITE_ROW) {
        answer_item *item = answer_add_item(&context->answer, "not_extracted", 0);
        char *text = sqlite3_mprintf("(%s)", (const char *)sqlite3_column_text(query, 0));
        answer_add_shown(item, "language", (const char *)sqlite3_column_text(query, 0), text);
        answer_add_text(item, "repos", (const char *)sqlite3_column_text(query, 1), ANSWER_SHOW_VALUE);
        sqlite3_free(text);
    }
    sqlite3_finalize(query);
}

/** Names on the shape the languages whose writes it reads and that no other language's writes are in it. */
static void add_coverage(answer_item *shape) {
    answer_add_text(shape, "covers", TARN_LANGUAGE_WITH_SINKS, ANSWER_SHOW_NAMED);
    answer_add_text(shape, "not_covered",
                    "C, TypeScript, shell and every other language, whose writes tarn does not read; those in scope "
                    "are listed as not extracted",
                    ANSWER_SHOW_NAMED);
}

/**
 * `files written` and `files read` (spec 6.5): the shape's facts in scope grouped by resolved target, each group with
 * the repos and orgs that write and read it, every computed site a group of its own, test files' sites left out
 * unless `--tests`, and the languages in scope whose writes are not extracted.
 */
static int answer_file_shape(read_context *context, const ask_shape *shape, const ask_reading *reading) {
    char *object = strcmp(shape_object(reading), "?") == 0 ? memory_copy_string("?")
                                                           : spelt_as_asked(reading->question, shape_object(reading));
    char *table = sqlite3_mprintf("fact_%s", strcmp(shape->fact_kind, "writes-file") == 0 ? "writes_file" : "reads_file");
    char *sql = sqlite3_mprintf("SELECT f.repo, f.file, f.line, f.target, r.org, f.resolution FROM \"%w\" f JOIN "
                                "scope_file c ON c.repo = f.repo AND c.file = f.file AND c.blob = f.blob JOIN repo r ON "
                                "r.key = f.repo WHERE (?1 = '?' OR f.target = ?1 OR instr(f.target, ?1) > 0) ORDER BY "
                                "f.resolution = 'computed', f.target, f.repo, f.file, f.line",
                                table);
    sqlite3_stmt *query = read_prepare(context, sql);
    string_list targets;
    size_t computed = 0;
    size_t sites = 0;
    size_t tests = 0;
    answer_item *item;
    char *note;
    string_list_init(&targets);
    sqlite3_bind_text(query, 1, object, -1, SQLITE_STATIC);
    while (query != NULL && sqlite3_step(query) == SQLITE_ROW) {
        const char *target = (const char *)sqlite3_column_text(query, 3);
        if (!context->options.tests && is_test_path((const char *)sqlite3_column_text(query, 1))) {
            tests++;
            continue;
        }
        sites++;
        if (strcmp((const char *)sqlite3_column_text(query, 5), "computed") == 0) {
            computed++;
        } else if (!string_list_contains(&targets, target)) {
            string_list_push(&targets, target);
        }
    }
    item = answer_add_item(&context->answer, "shape", 0);
    note = sqlite3_mprintf("%lld %s %s: %lld %s resolved, %lld computed; read from CMake only, the gate decided "
                           "against path extractors for C, TypeScript and shell; %lld in test files left out%s",
                           (long long)sites, shape->fact_kind, sites == 1 ? "site" : "sites", (long long)targets.count,
                           targets.count == 1 ? "target" : "targets", (long long)computed, (long long)tests,
                           context->options.tests ? "" : " (--tests counts them)");
    answer_add_text(item, "name", shape->name, ANSWER_SHOW_VALUE);
    answer_add_text(item, "note", note, ANSWER_SHOW_VALUE);
    sqlite3_free(note);
    if (shape->answer == ANSWER_WHO_WRITES) {
        add_coverage(item);
    }
    {
        size_t index;
        for (index = 0; index < targets.count; index++) {
            add_exact_group(context, table, targets.items[index]);
        }
    }
    sqlite3_reset(query);
    while (query != NULL && sqlite3_step(query) == SQLITE_ROW) {
        if (strcmp((const char *)sqlite3_column_text(query, 5), "computed") == 0 &&
            (context->options.tests || !is_test_path((const char *)sqlite3_column_text(query, 1)))) {
            add_computed_group(context, query);
        }
    }
    sqlite3_finalize(query);
    add_not_extracted(context);
    free(object);
    string_list_free(&targets);
    sqlite3_free(sql);
    sqlite3_free(table);
    return sites > 0;
}

static int is_question_word(const char *word) {
    static const char *const ignored[] = {"who",  "what", "which", "where", "how",  "the", "a",   "an",  "of",
                                          "is",   "are",  "does",  "do",    "that", "this", "our", "we", "in",
                                          "to",   "it",   "its",   "by",    NULL};
    size_t index;
    for (index = 0; ignored[index] != NULL; index++) {
        if (strcmp(word, ignored[index]) == 0) {
            return 1;
        }
    }
    return 0;
}

static int in_group(const char *word, const char *const *group) {
    size_t index;
    for (index = 0; group != NULL && group[index] != NULL; index++) {
        if (strcmp(word, group[index]) == 0) {
            return 1;
        }
    }
    return 0;
}

/**
 * The symbol a references shape asks about, spelt as the question spells it, since identifiers are compared by case:
 * the first word after the shape's own word that is neither a question word nor another of the shape's words.
 */
static char *symbol_asked(const char *question, const ask_reading *reading, const char *const *group) {
    size_t index;
    int after = 0;
    for (index = 0; index < reading->words.count; index++) {
        const char *word = reading->words.items[index];
        if (in_group(word, group)) {
            after = 1;
        } else if (after && !is_question_word(word)) {
            size_t length = strlen(word);
            const char *at;
            for (at = question; *at != '\0'; at++) {
                if (starts_ignoring_case(at, word, length)) {
                    return memory_copy_bytes(at, length);
                }
            }
            return memory_copy_string(word);
        }
    }
    return NULL;
}

/**
 * The names matching the symbol are found in the interned names first, then their postings by the posting key, which
 * leads with the name; the CTE is materialized and the joins are CROSS JOINs so SQLite keeps that order.
 * @implNote Left to itself the planner scanned every content row and every posting (1.7 million on the real tree,
 * 5.2 s for the query alone); in this order the same query takes 0.1 s.
 */
static const char references_sql[] =
    "WITH wanted(id, text) AS MATERIALIZED (SELECT id, text FROM name WHERE text = ?1 OR text GLOB ?1 || '_*' OR text "
    "GLOB '*_' || ?1 OR text GLOB '*_' || ?1 || '_*') SELECT c.repo, c.file, min(d.line), group_concat(DISTINCT "
    "w.text) FROM wanted w CROSS JOIN fact_references_data d ON d.identifier = w.id CROSS JOIN content c ON c.id = "
    "d.content JOIN scope_file s ON s.repo = c.repo AND s.file = c.file AND s.blob = c.blob GROUP BY c.repo, c.file "
    "ORDER BY c.repo, c.file";

/**
 * Every file in scope posting the symbol as a name or as an underscore-separated part of one (`runtime_processes_run`
 * for `processes`), once per file with the line it first appears on and the names it posts.
 */
static int answer_references(read_context *context, const char *question, const ask_reading *reading) {
    char *symbol = symbol_asked(question, reading, reading->shape->first);
    sqlite3_stmt *query;
    answer_item *item;
    char *note;
    long long file_count = 0;
    if (symbol == NULL) {
        return 0;
    }
    query = read_prepare(context, references_sql);
    sqlite3_bind_text(query, 1, symbol, -1, SQLITE_TRANSIENT);
    while (query != NULL && sqlite3_step(query) == SQLITE_ROW) {
        file_count++;
    }
    item = answer_add_item(&context->answer, "shape", 0);
    note = sqlite3_mprintf("%lld %s name %s or a name holding it as a part; not extracted: %s", file_count,
                           file_count == 1 ? "file" : "files", symbol, TARN_REFERENCES_NOT_EXTRACTED);
    answer_add_text(item, "name", reading->shape->name, ANSWER_SHOW_VALUE);
    answer_add_text(item, "note", note, ANSWER_SHOW_VALUE);
    sqlite3_free(note);
    sqlite3_reset(query);
    while (query != NULL && sqlite3_step(query) == SQLITE_ROW) {
        char *where = sqlite3_mprintf("%s/%s:%lld", (const char *)sqlite3_column_text(query, 0),
                                      (const char *)sqlite3_column_text(query, 1), sqlite3_column_int64(query, 2));
        item = answer_add_item(&context->answer, "file", 1);
        answer_add_text(item, "at", where, ANSWER_SHOW_VALUE);
        answer_add_text(item, "names", (const char *)sqlite3_column_text(query, 3), ANSWER_SHOW_VALUE);
        sqlite3_free(where);
    }
    sqlite3_finalize(query);
    free(symbol);
    return file_count > 0;
}

/** `pins`: what the repo named pins, else what pins the object a word names, else every pin in scope. */
static int answer_pins(read_context *context, const ask_shape *shape, const ask_reading *reading) {
    if (reading->repos.count > 0) {
        return shape_facts(context, shape->name, shape->fact_kind, reading->repos.items[0], "?", "");
    }
    return shape_facts(context, shape->name, shape->fact_kind, "?", shape_object(reading), "");
}

static int add_refusal(read_context *context, const char *name, const char *note) {
    answer_item *item = answer_add_item(&context->answer, "shape", 0);
    answer_add_text(item, "name", name, ANSWER_SHOW_VALUE);
    answer_add_text(item, "note", note, ANSWER_SHOW_VALUE);
    return 0;
}

/** `explains` and `changed` read a repo, a folder or a file; a section stands for its file. */
static int answer_entity_shape(read_context *context, const ask_reading *reading) {
    const tarn_target *entity = &reading->entity;
    size_t limit = context->options.limit > 0 ? context->options.limit : DEFAULT_LIMIT;
    if (entity->kind == TARGET_ORG) {
        return add_refusal(context, reading->shape->name, "this shape reads a repo, a folder or a file, not an org");
    }
    if (reading->shape->answer == ANSWER_EXPLAINS) {
        return shape_explains(context, entity);
    }
    if (reading->since != NULL && !history_since_is_valid(reading->since)) {
        return add_refusal(context, reading->shape->name, "since reads a day (YYYY-MM-DD) or a commit id");
    }
    return shape_changed(context, entity, reading->since, limit) > 0;
}

/** `reads-env` about the variable the question names in capitals, else each it names by its parts. */
static int answer_reads_env(read_context *context, const ask_reading *reading) {
    size_t index;
    int answered = 0;
    if (reading->variable != NULL || reading->variables.count == 0) {
        return shape_reads_env(context, reading->variable != NULL ? reading->variable : "?");
    }
    for (index = 0; index < reading->variables.count; index++) {
        answered |= shape_reads_env(context, reading->variables.items[index]);
    }
    return answered;
}

/** Runs the shape the words were read as; returns 1 when it answered with facts. */
static int answer_shape(read_context *context, const ask_reading *reading) {
    const ask_shape *shape = reading->shape;
    if (reading->what_is) {
        return answer_what_is(context, reading);
    }
    if (shape == NULL) {
        return 0;
    }
    switch (shape->answer) {
    case ANSWER_TASKS:
        if (has_any(&reading->words, queue_words) && shape_queue(context, &reading->repos, &reading->orgs)) {
            return 1;
        }
        return answer_tasks(context, reading);
    case ANSWER_READS_ENV:
        return answer_reads_env(context, reading);
    case ANSWER_REFERENCES:
        return answer_references(context, reading->question, reading);
    case ANSWER_FILES:
    case ANSWER_WHO_WRITES:
        return answer_file_shape(context, shape, reading);
    case ANSWER_PINS:
        return answer_pins(context, shape, reading);
    case ANSWER_PINNED_BY:
        return shape_pinned_by(context, reading->repos.items[0]);
    case ANSWER_EXPLAINS:
    case ANSWER_CHANGED:
        return answer_entity_shape(context, reading);
    default:
        return shape_facts(context, shape->name, shape->fact_kind, "?", shape_object(reading), "");
    }
}

typedef struct {
    char *repo;
    char *file;
} doc_key;

/** Where an FAQ target points: a path in the FAQ's own repo, or a GitHub URL of a repo the index holds. */
static int resolve_target(read_context *context, const char *faq_repo, const char *target, doc_key *key) {
    static const char github[] = "https://github.com/";
    const char *account = target + sizeof github - 1;
    const char *name;
    const char *after;
    const char *path;
    sqlite3_stmt *query;
    char *account_and_name;
    key->repo = NULL;
    key->file = NULL;
    if (strncmp(target, github, sizeof github - 1) != 0) {
        key->repo = memory_copy_string(faq_repo);
        key->file = memory_copy_string(target);
        return 1;
    }
    name = strchr(account, '/');
    after = name != NULL ? strchr(name + 1, '/') : NULL;
    if (after == NULL || (strncmp(after, "/blob/", 6) != 0 && strncmp(after, "/tree/", 6) != 0)) {
        return 0;
    }
    path = strchr(after + 6, '/');
    account_and_name = memory_copy_bytes(account, (size_t)(after - account));
    query = read_prepare(context, "SELECT key FROM repo WHERE account IS NOT NULL ORDER BY key");
    while (key->repo == NULL && query != NULL && sqlite3_step(query) == SQLITE_ROW) {
        const char *repo = (const char *)sqlite3_column_text(query, 0);
        string_list aliases;
        read_repo_aliases(context, repo, &aliases);
        if (string_list_contains(&aliases, account_and_name)) {
            key->repo = memory_copy_string(repo);
            key->file = memory_copy_string(path != NULL ? path + 1 : "");
        }
        string_list_free(&aliases);
    }
    sqlite3_finalize(query);
    free(account_and_name);
    return key->repo != NULL;
}

/** A section's tarn kind as shown, and `record` set in JSON for one kept as written, so a reader can weigh it. */
static void add_kind_fields(answer_item *item, const char *kind) {
    answer_add_text(item, "tarn_kind", kind, ANSWER_SHOW_VALUE);
    answer_add_number(item, "record", tarn_rank_is_record(kind), ANSWER_SHOW_HIDDEN);
}

static char *section_key(const ranked_section *section) {
    return sqlite3_mprintf("%s/%s:%lld", section->repo, section->file, section->line);
}

/** The sections of the doc a target names, or of its folder's README, that answer the question's words. */
static void add_target_section(read_context *context, const ask_reading *reading, const doc_key *key, size_t *rank,
                               string_list *listed) {
    ranked_section best[RANK_SECTIONS_PER_LINKED_DOC];
    size_t count = tarn_rank_best_in_doc(context, &reading->terms, key->repo, key->file, best);
    size_t index;
    for (index = 0; index < count; index++) {
        char *name = section_key(&best[index]);
        if (!string_list_contains(listed, name)) {
            answer_item *item = answer_add_item(&context->answer, "section", 1);
            answer_add_number(item, "rank", (long long)++*rank, ANSWER_SHOW_VALUE);
            answer_add_text(item, "name", name, ANSWER_SHOW_VALUE);
            answer_add_text(item, "title", best[index].title, ANSWER_SHOW_VALUE);
            add_kind_fields(item, best[index].kind);
            answer_add_text(item, "via", "faq", ANSWER_SHOW_NAMED);
            answer_add_text(item, "repo", best[index].repo, ANSWER_SHOW_HIDDEN);
            answer_add_text(item, "file", best[index].file, ANSWER_SHOW_HIDDEN);
            string_list_push(listed, name);
        }
        sqlite3_free(name);
        tarn_ranked_section_free(&best[index]);
    }
}

static void follow_faq_targets(read_context *context, const ask_reading *reading, sqlite3_stmt *entry, size_t *rank,
                               string_list *listed) {
    const char *repo = (const char *)sqlite3_column_text(entry, 0);
    const char *targets = (const char *)sqlite3_column_text(entry, 4);
    const char *at = targets != NULL ? targets : "";
    while (*at != '\0') {
        size_t length = strcspn(at, "\n");
        char *target = memory_copy_bytes(at, length);
        doc_key key;
        if (resolve_target(context, repo, target, &key)) {
            add_target_section(context, reading, &key, rank, listed);
        }
        free(key.repo);
        free(key.file);
        free(target);
        at += length;
        while (*at == '\n') {
            at++;
        }
    }
}

/** FAQ entries are never answers: each that matches is shown with the sections its links lead to. */
static int answer_faq(read_context *context, const ask_reading *reading, size_t *rank, string_list *listed) {
    sqlite3_stmt *query = read_prepare(context, "SELECT q.repo, q.file, q.line, q.question, q.targets FROM faq q JOIN "
                                                "scope_file r ON r.repo = q.repo AND r.file = q.file AND r.blob = "
                                                "q.blob ORDER BY q.repo, q.file, q.line");
    int found = 0;
    while (query != NULL && sqlite3_step(query) == SQLITE_ROW) {
        answer_item *item;
        char *where;
        if (!tarn_rank_faq_matches(&reading->words, (const char *)sqlite3_column_text(query, 3))) {
            continue;
        }
        item = answer_add_item(&context->answer, "faq", 0);
        where = sqlite3_mprintf("%s/%s:%lld", (const char *)sqlite3_column_text(query, 0),
                                (const char *)sqlite3_column_text(query, 1), sqlite3_column_int64(query, 2));
        answer_add_text(item, "question", (const char *)sqlite3_column_text(query, 3), ANSWER_SHOW_VALUE);
        answer_add_text(item, "at", where, ANSWER_SHOW_VALUE);
        sqlite3_free(where);
        follow_faq_targets(context, reading, query, rank, listed);
        found = 1;
    }
    sqlite3_finalize(query);
    return found;
}

static answer_item *listed_item(tarn_answer *answer, const char *name) {
    size_t index;
    for (index = 0; index < answer->count; index++) {
        const char *listed = answer_field_value(&answer->items[index], "name");
        if (strcmp(answer->items[index].kind, "section") == 0 && listed != NULL && strcmp(listed, name) == 0) {
            return &answer->items[index];
        }
    }
    return NULL;
}

/**
 * Lists the ranked sections after those an FAQ entry led to. Each carries `section_rank`, its place in the ranking
 * alone, so how well the sections rank can be read apart from what the FAQ adds.
 */
static void add_ranked(read_context *context, const ranked_sections *sections, size_t *rank, string_list *listed) {
    size_t index;
    for (index = 0; index < sections->count; index++) {
        const ranked_section *section = &sections->items[index];
        char *name = section_key(section);
        char score[32];
        answer_item *item;
        if (string_list_contains(listed, name)) {
            item = listed_item(&context->answer, name);
            if (item != NULL) {
                answer_add_number(item, "section_rank", (long long)index + 1, ANSWER_SHOW_HIDDEN);
            }
            sqlite3_free(name);
            continue;
        }
        string_list_push(listed, name);
        item = answer_add_item(&context->answer, "section", 0);
        answer_add_number(item, "rank", (long long)++*rank, ANSWER_SHOW_VALUE);
        answer_add_text(item, "name", name, ANSWER_SHOW_VALUE);
        answer_add_text(item, "title", section->title, ANSWER_SHOW_VALUE);
        add_kind_fields(item, section->kind);
        if (read_repo_dirty(context, section->repo)) {
            answer_add_text(item, "dirty", "dirty", ANSWER_SHOW_VALUE);
        }
        answer_add_text(item, "repo", section->repo, ANSWER_SHOW_HIDDEN);
        answer_add_text(item, "file", section->file, ANSWER_SHOW_HIDDEN);
        snprintf(score, sizeof score, "%.4f", section->score);
        answer_add_text(item, "score", score, ANSWER_SHOW_HIDDEN);
        answer_add_text(item, "excerpt", section->excerpt, ANSWER_SHOW_HIDDEN);
        answer_add_number(item, "section_rank", (long long)index + 1, ANSWER_SHOW_HIDDEN);
        sqlite3_free(name);
    }
}

static void record_gap(read_context *context, const char *question) {
    sqlite3_stmt *insert = read_prepare(context, "INSERT INTO gap(asked_at, question, scope) VALUES (?, ?, ?)");
    answer_item *item = answer_add_item(&context->answer, "gap", 0);
    sqlite3_bind_int64(insert, 1, (long long)time(NULL));
    sqlite3_bind_text(insert, 2, question, -1, SQLITE_STATIC);
    sqlite3_bind_text(insert, 3, answer_field_value(&context->answer.scope, "description"), -1, SQLITE_STATIC);
    if (insert != NULL) {
        sqlite3_step(insert);
    }
    sqlite3_finalize(insert);
    answer_add_text(item, "note", "no fact and no section answers this; it is in the gap log (tarn gaps)",
                    ANSWER_SHOW_VALUE);
}

static int ask(read_context *context, const char *question) {
    ask_reading reading;
    ranked_sections sections;
    rank_options options;
    string_list listed;
    size_t rank = 0;
    int answered;
    read_question(context, question, &reading);
    add_reading_item(context, &reading);
    answered = answer_shape(context, &reading);
    string_list_init(&listed);
    answered |= answer_faq(context, &reading, &rank, &listed);
    options.entity_orgs = &reading.orgs;
    options.limit = context->options.limit > 0 ? context->options.limit : DEFAULT_LIMIT;
    if (tarn_rank_sections(context, &reading.terms, &options, &sections) != 0) {
        fprintf(stderr, "tarn: the index refused the search: %s\n",
                sqlite3_errmsg(tarn_store_database(context->store)));
        string_list_free(&listed);
        free_reading(&reading);
        return EXIT_REFUSED;
    }
    add_ranked(context, &sections, &rank, &listed);
    if (!answered && rank == 0) {
        record_gap(context, question);
    }
    tarn_ranked_sections_free(&sections);
    string_list_free(&listed);
    free_reading(&reading);
    return 0;
}

static char *joined_words(const read_options *options) {
    size_t total = 1;
    int index;
    char *question;
    for (index = 0; index < options->word_count; index++) {
        total += strlen(options->words[index]) + 1;
    }
    question = memory_allocate(total);
    question[0] = '\0';
    for (index = 0; index < options->word_count; index++) {
        if (index > 0) {
            strcat(question, " ");
        }
        strcat(question, options->words[index]);
    }
    return question;
}

int command_ask_run(int argument_count, char **arguments) {
    read_options options;
    read_context context;
    char *question;
    int result;
    if (!read_parse_options(argument_count, arguments, usage, 1, &options)) {
        return EXIT_BAD_USAGE;
    }
    if (options.word_count == 0) {
        fputs(usage, stderr);
        free((void *)options.words);
        return EXIT_BAD_USAGE;
    }
    question = joined_words(&options);
    result = read_open(&context, "ask", &options);
    if (result == 0) {
        answer_add_text(&context.answer.scope, "question", question, ANSWER_SHOW_HIDDEN);
        result = ask(&context, question);
    }
    free(question);
    if (result != 0) {
        read_close(&context);
        return result;
    }
    read_finish(&context, stdout);
    return 0;
}
