#include "header_reader.h"

#include "doc_comment.h"
#include "header_account.h"
#include "header_code.h"
#include "header_parts.h"
#include "memory.h"
#include "source_content.h"

#include <stdlib.h>
#include <string.h>

static const source_text no_text = {NULL, 0, 0};

static source_text take_pending(header_reader *reader) {
    source_text pending = reader->pending;
    reader->pending = no_text;
    return pending;
}

static int documents_file(const source_text *comment) {
    doc_comment parsed;
    int found;
    doc_comment_parse(comment, &parsed);
    found = doc_comment_find(&parsed, "file") != NULL;
    doc_comment_free(&parsed);
    return found;
}

static void read_item_comment(header_reader *reader, size_t *place) {
    source_text comment = header_reader_comment(reader, place, reader->tokens.count);
    if (comment.start == NULL) {
        return;
    }
    if (doc_comment_is_trailing(&comment)) {
        if (reader->last_declaration != REFERENCE_NONE) {
            header_give_comment(&reader->file->declarations[reader->last_declaration].entry, &comment);
        }
    } else if (documents_file(&comment)) {
        reader->file->comment = reader->file->comment.start == NULL ? comment : reader->file->comment;
    } else {
        reader->pending = comment;
    }
}

static size_t add_declaration(header_reader *reader, reference_kind kind, reference_entry entry) {
    reference_file *file = reader->file;
    reference_declaration *declaration;
    file->declarations = memory_make_room(file->declarations, file->declaration_count, &file->declaration_capacity,
                                          sizeof *file->declarations);
    declaration = &file->declarations[file->declaration_count];
    memset(declaration, 0, sizeof *declaration);
    declaration->kind = kind;
    declaration->entry = entry;
    declaration->next = REFERENCE_NONE;
    declaration->is_first = 1;
    header_count_name(reader, &entry.name);
    reader->last_declaration = file->declaration_count;
    return file->declaration_count++;
}

static reference_kind declared_kind(const header_statement *statement, const declared_entry *declared) {
    if (header_statement_is(statement, 0, "typedef")) {
        return REFERENCE_TYPE;
    }
    return declared->is_function ? REFERENCE_FUNCTION : REFERENCE_VARIABLE;
}

/** The name a struct goes by: that of its typedef, else its tag, else whatever is declared with it. */
static source_text aggregate_name(const header_sentence *sentence, source_text tag, size_t *declarators) {
    const header_statement *statement = &sentence->tokens;
    size_t end = header_statement_find(statement, *declarators, statement->count, ",");
    header_declarator first = header_declarator_read(statement, *declarators, end, 0);
    int is_type = header_statement_is(statement, 0, "typedef");
    int is_plain = first.name != REFERENCE_NONE && first.name == *declarators;
    if (first.name == REFERENCE_NONE || first.is_ambiguous || (tag.start != NULL && !(is_type && is_plain))) {
        return tag;
    }
    *declarators = end + 1;
    return header_statement_text(statement, first.name);
}

static void add_aggregate(header_reader *reader, const header_sentence *sentence, size_t *declarators,
                          source_text comment) {
    const header_statement *statement = &sentence->tokens;
    int is_enum = header_statement_is(statement, sentence->keyword, "enum");
    size_t open = statement->places[sentence->body];
    size_t close = reader->tokens.items[open].partner;
    source_text name;
    reference_entry entry;
    part_target target = {reader, 0, 0};
    *declarators = header_statement_step(statement, sentence->body);
    name = aggregate_name(sentence, header_sentence_tag(sentence), declarators);
    if (name.start == NULL && !is_enum) {
        header_add_not_shown(reader->file, header_sentence_text(reader, sentence));
        *declarators = statement->count;
        return;
    }
    entry = header_new_entry(reader, name.start == NULL ? header_statement_text(statement, sentence->keyword) : name,
                             header_sentence_text(reader, sentence), sentence->first);
    entry.comment = comment;
    target.declaration = add_declaration(reader, is_enum ? REFERENCE_ENUM : REFERENCE_RECORD, entry);
    reader->file->declarations[target.declaration].is_anonymous = name.start == NULL;
    if (is_enum) {
        header_values_read(&target, open + 1, close);
    } else {
        header_members_read(&target, open + 1, close);
    }
}

/** Whether a statement only says that a struct exists, as `struct pond;`. */
static int is_forward(const header_statement *statement) {
    return statement->count == 2 && header_is_aggregate_word(statement, 0) &&
           header_statement_token(statement, 1)->kind == TOKEN_IDENTIFIER;
}

static int declares_nothing(const header_statement *statement) {
    return statement->count == 0 || header_statement_is(statement, 0, "_Static_assert") ||
           header_statement_is(statement, 0, "static_assert");
}

/** A struct that is only announced is an item when a comment says what it is. */
static void add_forward(header_reader *reader, const header_sentence *sentence, source_text comment) {
    source_text name = header_statement_text(&sentence->tokens, 1);
    reference_entry entry = header_new_entry(reader, name, header_sentence_text(reader, sentence), sentence->first);
    if (comment.start == NULL) {
        header_pass_over(reader, entry.declaration, name);
        return;
    }
    entry.comment = comment;
    add_declaration(reader, REFERENCE_RECORD, entry);
}

/** Whether one word alone follows the braces of a named struct: a variable, or a macro such as one that packs it. */
static int ends_in_doubtful_word(const header_sentence *sentence, size_t declarators) {
    const header_statement *statement = &sentence->tokens;
    return sentence->body != REFERENCE_NONE && !header_statement_is(statement, 0, "typedef") &&
           declarators == header_statement_step(statement, sentence->body) && declarators + 1 == statement->count;
}

static void add_items(header_reader *reader, const header_sentence *sentence, source_text comment) {
    const header_statement *statement = &sentence->tokens;
    declarator_range range = {0, 0, 0};
    int has_body = sentence->body != REFERENCE_NONE;
    if (declares_nothing(statement)) {
        header_pass_over(reader, header_sentence_text(reader, sentence), no_text);
        return;
    }
    if (is_forward(statement)) {
        add_forward(reader, sentence, comment);
        return;
    }
    if (has_body) {
        add_aggregate(reader, sentence, &range.first, comment);
    }
    if (ends_in_doubtful_word(sentence, range.first)) {
        header_add_not_shown(reader->file, header_statement_text(statement, range.first));
        return;
    }
    while (header_next_declarator(reader, sentence, &range)) {
        declared_entry declared;
        reader->last_declaration = REFERENCE_NONE;
        header_declared_entry(reader, sentence, range.first, range.end, !has_body && range.count == 1, &declared);
        if (declared.is_shown) {
            declared.entry.comment = header_declarator_comment(reader, sentence, &range);
            header_give_comment(&declared.entry, &comment);
            add_declaration(reader, declared_kind(statement, &declared), declared.entry);
        }
    }
}

/** Reads the names between the brackets of a macro, up to its `)`; returns 0 when they are too many. */
static int read_macro_parameters(tarn_lexer *lexer, reference_entry *entry) {
    lexer_token token = lexer_next(lexer);
    for (; token.kind != TOKEN_END && !lexer_token_is(&token, ")"); token = lexer_next(lexer)) {
        if (token.kind == TOKEN_IDENTIFIER && !header_add_parameter(entry, header_token_text(&token))) {
            return 0;
        }
        entry->is_variadic = entry->is_variadic || lexer_token_is(&token, ".");
    }
    return 1;
}

/** Takes the comment after a macro; any other documentation inside its line has no place on the page. */
static void read_line_comments(reference_file *file, tarn_lexer *lexer, reference_entry *entry) {
    lexer_token token;
    for (token = lexer_next(lexer); token.kind != TOKEN_END; token = lexer_next(lexer)) {
        source_text text = header_token_text(&token);
        if (token.kind != TOKEN_COMMENT || !doc_comment_is(&text)) {
            continue;
        }
        if (entry->comment.start == NULL && doc_comment_is_trailing(&text) && header_is_documentation(&text)) {
            entry->comment = text;
        } else if (!doc_comment_is_empty(&text)) {
            header_add_not_shown(file, text);
        }
    }
}

/** Reads a `#define` as an item; any other line but `#undef`, which takes one away again, declares nothing. */
static void read_definition(header_reader *reader, size_t place, source_text comment) {
    source_text line = header_reader_text(reader, place);
    tarn_lexer lexer;
    lexer_token word = header_directive_open(&line, &lexer);
    lexer_token name = lexer_next(&lexer);
    reference_entry entry;
    if (!lexer_token_is(&word, "define") && !lexer_token_is(&word, "undef")) {
        header_pass_over(reader, line, no_text);
    }
    if (!lexer_token_is(&word, "define") || name.kind != TOKEN_IDENTIFIER) {
        return;
    }
    entry = header_new_entry(reader, header_token_text(&name), line, place);
    entry.comment = comment;
    if (lexer.position < lexer.length && lexer.text[lexer.position] == '(') {
        lexer_next(&lexer);
        if (!read_macro_parameters(&lexer, &entry)) {
            free(entry.parameters);
            return;
        }
    }
    read_line_comments(reader->file, &lexer, &entry);
    add_declaration(reader, REFERENCE_CONSTANT, entry);
}

/** Reads the `#define` lines inside a statement, each with the comment right before it. */
static void read_inner_definitions(header_reader *reader, size_t place, size_t end) {
    source_text pending = no_text;
    while (place < end) {
        pending = header_follows_line(reader, place) ? no_text : pending;
        if (header_reader_is_kind(reader, place, TOKEN_COMMENT)) {
            source_text comment = header_reader_comment(reader, &place, end);
            pending = comment.start == NULL || doc_comment_is_trailing(&comment) ? pending : comment;
            continue;
        }
        if (header_reader_is_kind(reader, place, TOKEN_DIRECTIVE)) {
            read_definition(reader, place, pending);
        }
        pending = no_text;
        place++;
    }
}

static int read_item(header_reader *reader, size_t *place) {
    header_sentence sentence;
    source_text comment = take_pending(reader);
    size_t last;
    if (!header_sentence_read(reader, *place, reader->tokens.count, &sentence)) {
        header_sentence_free(&sentence);
        return header_fail(&reader->fault, header_reader_token(reader, *place)->line,
                           "the declaration here never ends");
    }
    add_items(reader, &sentence, comment);
    last = reader->last_declaration;
    read_inner_definitions(reader, sentence.first, sentence.last);
    reader->last_declaration = last;
    *place = sentence.next;
    header_sentence_free(&sentence);
    return 1;
}

static int read_next(header_reader *reader, size_t *place) {
    size_t lone_end = header_lone_macro_end(reader, *place, reader->tokens.count);
    if (header_follows_line(reader, *place)) {
        reader->pending = no_text;
        reader->last_declaration = REFERENCE_NONE;
    }
    if (header_reader_is_kind(reader, *place, TOKEN_COMMENT)) {
        read_item_comment(reader, place);
        return 1;
    }
    reader->last_declaration = REFERENCE_NONE;
    if (header_reader_is_kind(reader, *place, TOKEN_DIRECTIVE)) {
        read_definition(reader, (*place)++, take_pending(reader));
        return 1;
    }
    if (header_reader_is(reader, *place, "extern") && header_reader_is_kind(reader, *place + 1, TOKEN_STRING)) {
        int is_block = header_reader_is(reader, *place + 2, "{");
        size_t length = is_block ? 3 : 2;
        reader->pending = is_block ? no_text : reader->pending;
        header_pass_over(reader, header_token_range(&reader->tokens, *place, *place + length - 1), no_text);
        *place += length;
        return 1;
    }
    if (header_reader_is(reader, *place, ";") || header_reader_is(reader, *place, "}")) {
        header_pass_over(reader, header_reader_text(reader, (*place)++), no_text);
        return 1;
    }
    if (lone_end > *place) {
        header_add_not_shown(reader->file, header_token_range(&reader->tokens, *place, lone_end - 1));
        reader->pending = no_text;
        *place = lone_end;
        return 1;
    }
    return read_item(reader, place);
}

static int compare_by_name(const void *left, const void *right) {
    const reference_declaration *const *first = left;
    const reference_declaration *const *second = right;
    int order = source_text_compare(&(*first)->entry.name, &(*second)->entry.name);
    if (order != 0) {
        return order;
    }
    return *first < *second ? -1 : *first > *second;
}

/** Joins the declarations of each name, in the order they are written. */
static void join_same_names(reference_file *file) {
    reference_declaration **sorted = memory_allocate(file->declaration_count * sizeof *sorted);
    size_t index;
    for (index = 0; index < file->declaration_count; index++) {
        sorted[index] = &file->declarations[index];
    }
    qsort(sorted, file->declaration_count, sizeof *sorted, compare_by_name);
    for (index = 1; index < file->declaration_count; index++) {
        if (!sorted[index]->is_anonymous && !sorted[index - 1]->is_anonymous &&
            source_text_equal(&sorted[index]->entry.name, &sorted[index - 1]->entry.name)) {
            sorted[index - 1]->next = (size_t)(sorted[index] - file->declarations);
            sorted[index]->is_first = 0;
        }
    }
    free(sorted);
}

static int read_file(header_reader *reader) {
    reference_file *file = reader->file;
    size_t place = 0;
    if (!header_tokens_read(file, &reader->tokens, &reader->fault)) {
        return 0;
    }
    while (place < reader->tokens.count) {
        if (!read_next(reader, &place) || reader->fault.text[0] != '\0') {
            return 0;
        }
    }
    join_same_names(file);
    header_account_for_all(reader);
    return file->not_shown_count <= HEADER_MAXIMUM_NAMES ||
           header_fail(&reader->fault, file->not_shown[HEADER_MAXIMUM_NAMES].line,
                       "more than %u texts of it cannot be shown", HEADER_MAXIMUM_NAMES);
}

static int load_content(header_reader *reader, const char *content, size_t length) {
    size_t bad_line;
    if (length > HEADER_MAXIMUM_BYTES) {
        return header_fail(&reader->fault, 0, "the file holds more than %u bytes", HEADER_MAXIMUM_BYTES);
    }
    reader->file->content = source_content_normalize(content, length, &reader->file->length, &bad_line);
    return reader->file->content != NULL || header_fail(&reader->fault, bad_line, "a byte here is not UTF-8");
}

int header_read(const char *path, const char *content, size_t length, report *out, reference_file *file) {
    header_reader reader;
    int is_read;
    memset(&reader, 0, sizeof reader);
    memset(file, 0, sizeof *file);
    reader.last_declaration = REFERENCE_NONE;
    file->path = memory_copy_string(path);
    file->language = "c";
    file->write_code = header_write_code;
    reader.file = file;
    is_read = load_content(&reader, content, length) && read_file(&reader);
    if (!is_read) {
        report_add(out, SEVERITY_REFUSED, path, reader.fault.line, "header-unreadable", "%s", reader.fault.text);
    }
    free(reader.passed);
    free(reader.tokens.items);
    return is_read;
}
