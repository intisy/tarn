#include "header_tokens.h"

#include "header_reader.h"
#include "memory.h"
#include "source_content.h"

#include <stdio.h>
#include <string.h>

typedef enum { BRANCH_SHOWN, BRANCH_DEAD, BRANCH_CPLUSPLUS } branch_kind;

/** One open condition and the branch of it that is being read. */
typedef struct {
    source_text opening;
    branch_kind branch;
    branch_kind else_branch;
    int has_else;
    /** 1 when its first branch and its `#else` say nothing a reader must know. */
    int is_silent;
    /** 1 when its dead branch is in the file's not_shown already. */
    int is_noted;
    size_t outer;
    size_t condition;
    /** The last branch of it the file's conditions hold, or REFERENCE_NONE. */
    size_t last_branch;
} condition_level;

typedef struct {
    reference_file *file;
    header_tokens *out;
    header_fault *fault;
    condition_level levels[HEADER_MAXIMUM_DEPTH];
    size_t level_count;
    size_t brackets[HEADER_MAXIMUM_DEPTH];
    size_t bracket_count;
    /** 1 until the first condition or declaration was read, which alone can be the include guard. */
    int may_open_guard;
    /** 1 while the line just read is the condition of what may be the include guard. */
    int follows_guard;
    /** 1 when something was left out since the token kept last. */
    int has_skipped;
    /** What the C++ branch being read holds beside `extern "C"`. */
    source_text cplusplus;
} token_reader;

int header_fail(header_fault *fault, size_t line, const char *format, ...) {
    va_list arguments;
    if (fault->text[0] == '\0') {
        fault->line = line;
        va_start(arguments, format);
        vsnprintf(fault->text, sizeof fault->text, format, arguments);
        va_end(arguments);
    }
    return 0;
}

const lexer_token *header_token_at(const header_tokens *tokens, size_t place) {
    return &tokens->items[place].token;
}

int header_token_is(const header_tokens *tokens, size_t place, const char *text) {
    const lexer_token *token = header_token_at(tokens, place);
    return token->kind != TOKEN_STRING && lexer_token_is(token, text);
}

source_text header_token_text(const lexer_token *token) {
    size_t quotes = token->kind == TOKEN_STRING ? 1 : 0;
    return source_text_from(token->start - quotes, token->length + 2 * quotes, token->line);
}

static void extend_to(source_text *text, const lexer_token *last) {
    source_text end = header_token_text(last);
    text->length = (size_t)(end.start - text->start) + end.length;
}

source_text header_token_range(const header_tokens *tokens, size_t first, size_t last) {
    source_text text = header_token_text(header_token_at(tokens, first));
    extend_to(&text, header_token_at(tokens, last));
    return text;
}

void header_add_not_shown(reference_file *file, source_text text) {
    file->not_shown = memory_make_room(file->not_shown, file->not_shown_count, &file->not_shown_capacity,
                                       sizeof *file->not_shown);
    file->not_shown[file->not_shown_count++] = text;
}

lexer_token header_directive_open(const source_text *directive, tarn_lexer *lexer) {
    lexer_init(lexer, directive->start + 1, directive->length - 1, LEXER_C_DECLARATIONS);
    lexer->line = directive->line;
    return lexer_next(lexer);
}

/** Whether a line is exactly the tokens of `expected`, which spaces separate. */
static int condition_reads(const source_text *directive, const char *expected) {
    tarn_lexer lexer;
    lexer_token token;
    for (token = header_directive_open(directive, &lexer); token.kind != TOKEN_END; token = lexer_next(&lexer)) {
        size_t length = strcspn(expected, " ");
        if (token.kind == TOKEN_COMMENT) {
            continue;
        }
        if (token.length != length || memcmp(token.start, expected, length) != 0) {
            return 0;
        }
        expected += length + (expected[length] == ' ');
    }
    return expected[0] == '\0';
}

static branch_kind branch_of(const source_text *directive) {
    if (condition_reads(directive, "if 0")) {
        return BRANCH_DEAD;
    }
    if (condition_reads(directive, "ifdef __cplusplus") || condition_reads(directive, "if defined __cplusplus") ||
        condition_reads(directive, "if defined ( __cplusplus )")) {
        return BRANCH_CPLUSPLUS;
    }
    return BRANCH_SHOWN;
}

static int is_without_cplusplus(const source_text *directive) {
    return condition_reads(directive, "ifndef __cplusplus") || condition_reads(directive, "if ! defined __cplusplus") ||
           condition_reads(directive, "if ! defined ( __cplusplus )");
}

/** Adds the branch of a level that a line opens, and makes it the one being read. */
static void add_condition(reference_file *file, condition_level *level, source_text branch) {
    reference_condition *condition;
    file->conditions = memory_make_room(file->conditions, file->condition_count, &file->condition_capacity,
                                        sizeof *file->conditions);
    condition = &file->conditions[file->condition_count];
    memset(condition, 0, sizeof *condition);
    condition->opening = level->opening;
    condition->branch = branch;
    condition->previous = level->last_branch;
    condition->outer = level->outer;
    level->condition = file->condition_count++;
    level->last_branch = level->condition;
}

static size_t current_condition(const token_reader *reader) {
    return reader->level_count == 0 ? REFERENCE_NONE : reader->levels[reader->level_count - 1].condition;
}

/** What hides the tokens being read, the outermost cause first. */
static branch_kind hidden_by(const token_reader *reader) {
    size_t level;
    for (level = 0; level < reader->level_count; level++) {
        if (reader->levels[level].branch != BRANCH_SHOWN) {
            return reader->levels[level].branch;
        }
    }
    return BRANCH_SHOWN;
}

static int open_condition(token_reader *reader, const source_text *directive) {
    static const source_text no_text = {NULL, 0, 0};
    condition_level *level;
    size_t outer = current_condition(reader);
    if (reader->level_count == HEADER_MAXIMUM_DEPTH) {
        return header_fail(reader->fault, directive->line, "conditions nest deeper than %u", HEADER_MAXIMUM_DEPTH);
    }
    level = &reader->levels[reader->level_count++];
    memset(level, 0, sizeof *level);
    level->opening = *directive;
    level->branch = branch_of(directive);
    level->else_branch = is_without_cplusplus(directive) ? BRANCH_CPLUSPLUS : BRANCH_SHOWN;
    level->is_silent = level->branch != BRANCH_SHOWN || level->else_branch != BRANCH_SHOWN;
    level->outer = outer;
    level->condition = outer;
    level->last_branch = REFERENCE_NONE;
    if (!level->is_silent) {
        add_condition(reader->file, level, no_text);
    }
    return 1;
}

static int change_branch(token_reader *reader, const source_text *directive, const char *word) {
    int is_else = strcmp(word, "else") == 0;
    condition_level *level;
    reader->follows_guard = 0;
    if (reader->level_count == 0) {
        return header_fail(reader->fault, directive->line, "#%s without a condition", word);
    }
    level = &reader->levels[reader->level_count - 1];
    if (level->has_else) {
        return header_fail(reader->fault, directive->line, "#%s after the #else of its condition", word);
    }
    level->has_else = is_else;
    level->branch = is_else ? level->else_branch : BRANCH_SHOWN;
    level->condition = level->outer;
    if (!is_else || !level->is_silent) {
        add_condition(reader->file, level, *directive);
    }
    return 1;
}

static int close_condition(token_reader *reader, const source_text *directive) {
    size_t branch;
    reader->follows_guard = 0;
    if (reader->level_count == 0) {
        return header_fail(reader->fault, directive->line, "#endif without a condition");
    }
    branch = reader->levels[--reader->level_count].last_branch;
    for (; branch != REFERENCE_NONE; branch = reader->file->conditions[branch].previous) {
        reader->file->conditions[branch].closing = *directive;
    }
    return 1;
}

static void settle_cplusplus(token_reader *reader) {
    if (reader->cplusplus.start != NULL) {
        header_add_not_shown(reader->file, reader->cplusplus);
        reader->cplusplus.start = NULL;
    }
}

/** Reads a line that opens, changes or closes a condition; returns 0 with `is_condition` 0 for any other line. */
static int read_condition(token_reader *reader, const source_text *directive, int *is_condition) {
    tarn_lexer lexer;
    lexer_token word = header_directive_open(directive, &lexer);
    *is_condition = 1;
    if (lexer_token_is(&word, "if") || lexer_token_is(&word, "ifdef") || lexer_token_is(&word, "ifndef")) {
        reader->follows_guard = reader->may_open_guard;
        reader->may_open_guard = 0;
        return open_condition(reader, directive);
    }
    settle_cplusplus(reader);
    if (lexer_token_is(&word, "elif") || lexer_token_is(&word, "elifdef") || lexer_token_is(&word, "elifndef")) {
        return change_branch(reader, directive, "elif");
    }
    if (lexer_token_is(&word, "else")) {
        return change_branch(reader, directive, "else");
    }
    if (lexer_token_is(&word, "endif")) {
        return close_condition(reader, directive);
    }
    *is_condition = 0;
    return 0;
}

static int is_named_in(const source_text *directive, const lexer_token *name) {
    tarn_lexer lexer;
    lexer_token asked;
    for (asked = header_directive_open(directive, &lexer); asked.kind != TOKEN_END; asked = lexer_next(&lexer)) {
        if (asked.length == name->length && memcmp(asked.start, name->start, name->length) == 0) {
            return 1;
        }
    }
    return 0;
}

/** Whether a line defines, not as a function, a name that the condition before it asks for. */
static int may_be_guard(const token_reader *reader, const source_text *directive, int *has_value) {
    tarn_lexer lexer;
    lexer_token word = header_directive_open(directive, &lexer);
    lexer_token name = lexer_next(&lexer);
    int is_function = lexer.position < lexer.length && lexer.text[lexer.position] == '(';
    *has_value = lexer_next(&lexer).kind != TOKEN_END;
    return lexer_token_is(&word, "define") && name.kind == TOKEN_IDENTIFIER && !is_function &&
           is_named_in(&reader->levels[reader->level_count - 1].opening, &name);
}

/** What a line does to the depth of conditions: 1, -1, or 0 for a line that is no `#if` or `#endif`. */
static int depth_change(const lexer_token *token, int *is_branch) {
    source_text directive = header_token_text(token);
    tarn_lexer lexer;
    lexer_token word = header_directive_open(&directive, &lexer);
    *is_branch = word.length > 2 && memcmp(word.start, "el", 2) == 0;
    if (lexer_token_is(&word, "endif")) {
        return -1;
    }
    return word.length >= 2 && memcmp(word.start, "if", 2) == 0;
}

/**
 * Whether the condition a definition stands in holds more than it, and, for one with a value, everything after it: a
 * guard holds the header, while a condition around the definition alone gives a constant what it is unless another
 * file did.
 */
static int holds_header(const token_reader *reader, const source_text *directive, int has_value) {
    const char *after = directive->start + directive->length;
    tarn_lexer lexer;
    lexer_token token;
    size_t depth = 1;
    int holds_more = 0;
    int is_branch = 0;
    lexer_init(&lexer, after, (size_t)(reader->file->content + reader->file->length - after), LEXER_C_DECLARATIONS);
    for (token = lexer_next(&lexer); token.kind != TOKEN_END && depth > 0; token = lexer_next(&lexer)) {
        if (token.kind == TOKEN_DIRECTIVE) {
            depth += (size_t)depth_change(&token, &is_branch);
            if (is_branch && depth == 1) {
                return 0;
            }
        }
        holds_more = holds_more || (token.kind != TOKEN_COMMENT && depth > 0);
    }
    while (token.kind == TOKEN_COMMENT) {
        token = lexer_next(&lexer);
    }
    return holds_more && (!has_value || token.kind == TOKEN_END);
}

static int skip_guard(token_reader *reader, const source_text *directive) {
    condition_level *level;
    int has_value;
    if (!reader->follows_guard || !may_be_guard(reader, directive, &has_value) ||
        !holds_header(reader, directive, has_value)) {
        return 0;
    }
    level = &reader->levels[reader->level_count - 1];
    level->is_silent = 1;
    level->condition = level->outer;
    return 1;
}

static void note_cplusplus_line(token_reader *reader, const source_text *directive) {
    tarn_lexer lexer;
    lexer_token word = header_directive_open(directive, &lexer);
    if (lexer_token_is(&word, "define")) {
        header_add_not_shown(reader->file, *directive);
    }
}

static void note_cplusplus(token_reader *reader, const lexer_token *token) {
    int is_linkage = lexer_token_is(token, "extern") || token->kind == TOKEN_STRING || lexer_token_is(token, "{") ||
                     lexer_token_is(token, "}");
    if (token->kind == TOKEN_COMMENT) {
        return;
    }
    if (token->kind == TOKEN_DIRECTIVE) {
        source_text directive = header_token_text(token);
        note_cplusplus_line(reader, &directive);
        return;
    }
    if (reader->cplusplus.start != NULL) {
        extend_to(&reader->cplusplus, token);
    } else if (!is_linkage) {
        reader->cplusplus = header_token_text(token);
    }
}

/** Notes a branch under `#if 0` once, by its opening line, when it holds anything. */
static void note_dead(token_reader *reader) {
    size_t level = 0;
    while (reader->levels[level].branch == BRANCH_SHOWN) {
        level++;
    }
    if (!reader->levels[level].is_noted) {
        header_add_not_shown(reader->file, reader->levels[level].opening);
        reader->levels[level].is_noted = 1;
    }
}

static int check_whole(const token_reader *reader, const lexer_token *token) {
    const char *end = reader->file->content + reader->file->length;
    if (token->kind == TOKEN_COMMENT && token->start[1] == '*' &&
        (token->length < 4 || memcmp(token->start + token->length - 2, "*/", 2) != 0)) {
        return header_fail(reader->fault, token->line, "the comment here is never closed");
    }
    if (token->kind == TOKEN_STRING &&
        (token->start + token->length == end || token->start[token->length] != token->start[-1])) {
        return header_fail(reader->fault, token->line, "the string here is never closed");
    }
    return 1;
}

static char closing_of(char open) {
    return open == '(' ? ')' : open == '[' ? ']' : '}';
}

static int close_bracket(token_reader *reader, size_t place) {
    const lexer_token *token = header_token_at(reader->out, place);
    size_t open;
    const lexer_token *opening;
    if (reader->bracket_count == 0) {
        return header_fail(reader->fault, token->line, "the %c here closes nothing", token->start[0]);
    }
    open = reader->brackets[--reader->bracket_count];
    opening = header_token_at(reader->out, open);
    if (closing_of(opening->start[0]) != token->start[0]) {
        return header_fail(reader->fault, token->line, "the %c here closes a %c of line %zu", token->start[0],
                           opening->start[0], opening->line);
    }
    reader->out->items[open].partner = place;
    reader->out->items[place].partner = open;
    return 1;
}

static int match_bracket(token_reader *reader, size_t place) {
    const lexer_token *token = header_token_at(reader->out, place);
    if (token->kind != TOKEN_PUNCTUATION || strchr("()[]{}", token->start[0]) == NULL) {
        return 1;
    }
    if (strchr("([{", token->start[0]) == NULL) {
        return close_bracket(reader, place);
    }
    if (reader->bracket_count == HEADER_MAXIMUM_DEPTH) {
        return header_fail(reader->fault, token->line, "brackets nest deeper than %u", HEADER_MAXIMUM_DEPTH);
    }
    reader->brackets[reader->bracket_count++] = place;
    return 1;
}

static int keep_token(token_reader *reader, const lexer_token *token) {
    header_tokens *out = reader->out;
    header_token *kept;
    if (!check_whole(reader, token)) {
        return 0;
    }
    out->items = memory_make_room(out->items, out->count, &out->capacity, sizeof *out->items);
    kept = &out->items[out->count];
    kept->token = *token;
    kept->partner = REFERENCE_NONE;
    kept->condition = current_condition(reader);
    kept->follows_line = reader->has_skipped;
    reader->has_skipped = 0;
    return match_bracket(reader, out->count++);
}

/** Whether a token holds a broken character; one outside strings comes as punctuation, byte by byte. */
static int is_token_broken(const lexer_token *token) {
    int is_first_byte = token->length == 1 && token->start[0] == SOURCE_CONTENT_BROKEN[0];
    return source_content_is_broken(token->start, is_first_byte ? strlen(SOURCE_CONTENT_BROKEN) : token->length);
}

/** Whether code can be shown as it was written; a comment that cannot is left out later. */
static int is_code_whole(const lexer_token *token) {
    source_text directive = header_token_text(token);
    tarn_lexer lexer;
    lexer_token part;
    if (token->kind == TOKEN_COMMENT || !is_token_broken(token)) {
        return 1;
    }
    if (token->kind != TOKEN_DIRECTIVE) {
        return 0;
    }
    for (part = header_directive_open(&directive, &lexer); part.kind != TOKEN_END; part = lexer_next(&lexer)) {
        if (part.kind != TOKEN_COMMENT && is_token_broken(&part)) {
            return 0;
        }
    }
    return 1;
}

static int read_token(token_reader *reader, const lexer_token *token) {
    if (hidden_by(reader) == BRANCH_SHOWN && !is_code_whole(token)) {
        return header_fail(reader->fault, token->line, "a byte here is not UTF-8");
    }
    if (token->kind == TOKEN_DIRECTIVE) {
        source_text directive = header_token_text(token);
        int is_condition;
        int is_read = read_condition(reader, &directive, &is_condition);
        if (is_condition) {
            reader->has_skipped = 1;
            return is_read;
        }
        if (skip_guard(reader, &directive)) {
            reader->follows_guard = 0;
            reader->has_skipped = 1;
            return 1;
        }
    }
    if (token->kind != TOKEN_COMMENT) {
        reader->follows_guard = 0;
        reader->may_open_guard = reader->may_open_guard && token->kind == TOKEN_DIRECTIVE;
    }
    switch (hidden_by(reader)) {
    case BRANCH_DEAD:
        note_dead(reader);
        return 1;
    case BRANCH_CPLUSPLUS:
        note_cplusplus(reader, token);
        return 1;
    default:
        return keep_token(reader, token);
    }
}

static int check_all_closed(const token_reader *reader) {
    if (reader->level_count > 0) {
        return header_fail(reader->fault, reader->levels[reader->level_count - 1].opening.line,
                           "the condition here is never closed");
    }
    if (reader->bracket_count > 0) {
        const lexer_token *open = header_token_at(reader->out, reader->brackets[reader->bracket_count - 1]);
        return header_fail(reader->fault, open->line, "the %c here is never closed", open->start[0]);
    }
    return 1;
}

int header_tokens_read(reference_file *file, header_tokens *out, header_fault *fault) {
    token_reader reader;
    tarn_lexer lexer;
    lexer_token token;
    memset(&reader, 0, sizeof reader);
    memset(out, 0, sizeof *out);
    reader.file = file;
    reader.out = out;
    reader.fault = fault;
    reader.may_open_guard = 1;
    lexer_init(&lexer, file->content, file->length, LEXER_C_DECLARATIONS);
    for (token = lexer_next(&lexer); token.kind != TOKEN_END; token = lexer_next(&lexer)) {
        if (!read_token(&reader, &token)) {
            return 0;
        }
    }
    return check_all_closed(&reader);
}
