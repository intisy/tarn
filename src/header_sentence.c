#include "header_sentence.h"

#include "doc_comment.h"
#include "header_reader.h"
#include "memory.h"

#include <stdlib.h>
#include <string.h>

static const source_text no_text = {NULL, 0, 0};

const lexer_token *header_reader_token(const header_reader *reader, size_t place) {
    return header_token_at(&reader->tokens, place);
}

int header_reader_is(const header_reader *reader, size_t place, const char *text) {
    return place < reader->tokens.count && header_token_is(&reader->tokens, place, text);
}

int header_reader_is_kind(const header_reader *reader, size_t place, token_kind kind) {
    return place < reader->tokens.count && header_reader_token(reader, place)->kind == kind;
}

source_text header_reader_text(const header_reader *reader, size_t place) {
    return header_token_range(&reader->tokens, place, place);
}

size_t header_reader_step(const header_reader *reader, size_t place) {
    size_t partner = reader->tokens.items[place].partner;
    return partner != REFERENCE_NONE && partner > place ? partner + 1 : place + 1;
}

void header_pass_over(header_reader *reader, source_text text, source_text name) {
    reader->passed = memory_make_room(reader->passed, reader->passed_count, &reader->passed_capacity,
                                      sizeof *reader->passed);
    reader->passed[reader->passed_count].text = text;
    reader->passed[reader->passed_count++].name = name;
}

static int is_line_comment(const lexer_token *token) {
    return token->kind == TOKEN_COMMENT && token->start[1] == '/';
}

int header_is_documentation(const source_text *comment) {
    return doc_comment_is(comment) && !doc_comment_is_empty(comment) &&
           comment->length <= HEADER_MAXIMUM_COMMENT_BYTES;
}

source_text header_reader_comment(const header_reader *reader, size_t *place, size_t end) {
    size_t first = *place;
    source_text comment = header_reader_text(reader, first);
    int is_trailing = doc_comment_is_trailing(&comment);
    int runs_on = is_line_comment(header_reader_token(reader, first)) && doc_comment_is(&comment);
    *place = first + 1;
    while (runs_on && *place < end && is_line_comment(header_reader_token(reader, *place)) &&
           header_reader_token(reader, *place)->line == header_reader_token(reader, *place - 1)->line + 1) {
        source_text next = header_reader_text(reader, *place);
        if (!doc_comment_is(&next) || doc_comment_is_trailing(&next) != is_trailing) {
            break;
        }
        (*place)++;
    }
    comment = header_token_range(&reader->tokens, first, *place - 1);
    return header_is_documentation(&comment) ? comment : no_text;
}

int header_follows_line(const header_reader *reader, size_t place) {
    return reader->tokens.items[place].follows_line;
}

int header_trailing_comment_at(const header_reader *reader, size_t place) {
    source_text comment;
    if (!header_reader_is_kind(reader, place, TOKEN_COMMENT) || header_follows_line(reader, place)) {
        return 0;
    }
    comment = header_reader_text(reader, place);
    return header_is_documentation(&comment) && doc_comment_is_trailing(&comment);
}

void header_give_comment(reference_entry *entry, const source_text *comment) {
    if (entry->comment.start == NULL) {
        entry->comment = *comment;
    }
}

/** How many places an attribute takes at `place`, or 0 when none stands there. */
static size_t attribute_length(const header_reader *reader, size_t place) {
    static const char *const words[] = {"__attribute__", "__attribute", "__declspec", "_Alignas", "alignas",
                                        "__asm__",       "__asm",       "asm"};
    size_t index;
    if (header_reader_is(reader, place, "__extension__")) {
        return 1;
    }
    if (header_reader_is(reader, place, "[") && header_reader_is(reader, place + 1, "[")) {
        return header_reader_step(reader, place) - place;
    }
    for (index = 0; index < sizeof words / sizeof words[0]; index++) {
        if (header_reader_is(reader, place, words[index]) && header_reader_is(reader, place + 1, "(")) {
            return header_reader_step(reader, place + 1) - place;
        }
    }
    return 0;
}

/** The `struct`, `union` or `enum` whose braces open after the tokens read so far, or REFERENCE_NONE. */
static size_t find_aggregate(const header_statement *statement) {
    size_t index = statement->count;
    if (index > 0 && header_statement_is(statement, index - 1, ")")) {
        return REFERENCE_NONE;
    }
    while (index > 0) {
        index--;
        if (header_is_aggregate_word(statement, index)) {
            return index;
        }
        if (header_statement_token(statement, index)->kind == TOKEN_PUNCTUATION &&
            strchr("():", header_statement_token(statement, index)->start[0]) == NULL) {
            return REFERENCE_NONE;
        }
    }
    return REFERENCE_NONE;
}

static void add_group(header_sentence *sentence, size_t place, size_t end) {
    for (; place < end; place++) {
        token_kind kind = header_token_at(sentence->tokens.tokens, place)->kind;
        if (kind != TOKEN_COMMENT && kind != TOKEN_DIRECTIVE) {
            header_statement_add(&sentence->tokens, place);
        }
    }
}

/** The place after a word and the brackets that follow it. */
static size_t macro_end(const header_reader *reader, size_t place) {
    return header_reader_is(reader, place + 1, "(") ? header_reader_step(reader, place + 1) : place + 1;
}

/** Whether a token at a place is no part of the statement around it. */
static int is_aside(const header_reader *reader, size_t place) {
    return header_reader_is_kind(reader, place, TOKEN_COMMENT) || header_reader_is_kind(reader, place, TOKEN_DIRECTIVE);
}

/** Whether a line starts at `after` that cannot go on from the macro at `place`. */
static int starts_anew(const header_reader *reader, size_t place, size_t after) {
    source_text word = header_reader_text(reader, place);
    source_text next = header_reader_text(reader, after);
    return is_aside(reader, after) ||
           (after > place + 1 && source_text_equal(&word, &next));
}

size_t header_lone_macro_end(const header_reader *reader, size_t place, size_t end) {
    size_t after;
    size_t last_line;
    size_t next_line;
    if (!header_reader_is_kind(reader, place, TOKEN_IDENTIFIER) ||
        header_is_type_word(header_reader_token(reader, place)) || attribute_length(reader, place) > 0) {
        return place;
    }
    after = macro_end(reader, place);
    if (after >= end) {
        return after;
    }
    last_line = header_reader_token(reader, after - 1)->line;
    next_line = header_reader_token(reader, after)->line;
    return next_line > last_line + 1 || (next_line > last_line && starts_anew(reader, place, after)) ? after : place;
}

static void open_sentence(const header_reader *reader, size_t place, header_sentence *sentence) {
    memset(sentence, 0, sizeof *sentence);
    sentence->tokens.tokens = &reader->tokens;
    sentence->first = place;
    sentence->last = place;
    sentence->body = REFERENCE_NONE;
    sentence->keyword = REFERENCE_NONE;
}

/** Takes the braces at `place`. Returns 1 when they are the body of a function, which ends the statement. */
static int read_braces(header_reader *reader, header_sentence *sentence, size_t place, int has_value) {
    size_t keyword = has_value ? REFERENCE_NONE : find_aggregate(&sentence->tokens);
    if (!has_value && keyword == REFERENCE_NONE) {
        sentence->next = header_reader_step(reader, place);
        header_pass_over(reader, header_token_range(&reader->tokens, place, sentence->next - 1), no_text);
        return 1;
    }
    if (keyword != REFERENCE_NONE && sentence->body == REFERENCE_NONE) {
        sentence->keyword = keyword;
        sentence->body = sentence->tokens.count;
    }
    add_group(sentence, place, header_reader_step(reader, place));
    return 0;
}

int header_sentence_read(header_reader *reader, size_t place, size_t end, header_sentence *sentence) {
    int has_value = 0;
    open_sentence(reader, place, sentence);
    while (place < end) {
        size_t attribute = attribute_length(reader, place);
        size_t after = attribute > 0 ? place + attribute : header_reader_step(reader, place);
        if (header_reader_is(reader, place, ";")) {
            sentence->last = place;
            sentence->next = place + 1;
            return 1;
        }
        if (header_reader_is(reader, place, "{")) {
            if (read_braces(reader, sentence, place, has_value)) {
                return 1;
            }
        } else if (attribute == 0) {
            add_group(sentence, place, after);
        }
        if (!is_aside(reader, place)) {
            sentence->last = after - 1;
        }
        has_value = has_value || header_reader_is(reader, place, "=");
        place = after;
    }
    return header_fail(&reader->fault, header_reader_token(reader, sentence->first)->line,
                       "the declaration here never ends");
}

void header_sentence_free(header_sentence *sentence) {
    free(sentence->tokens.places);
}

source_text header_sentence_text(const header_reader *reader, const header_sentence *sentence) {
    return header_token_range(&reader->tokens, sentence->first, sentence->last);
}

reference_entry header_new_entry(const header_reader *reader, source_text name, source_text declaration, size_t place) {
    reference_entry entry;
    memset(&entry, 0, sizeof entry);
    entry.name = name;
    entry.declaration = declaration;
    entry.condition = reader->tokens.items[place].condition;
    return entry;
}

source_text header_statement_text(const header_statement *statement, size_t index) {
    return header_token_range(statement->tokens, statement->places[index], statement->places[index]);
}

source_text header_sentence_tag(const header_sentence *sentence) {
    const header_statement *statement = &sentence->tokens;
    size_t index;
    source_text tag = {NULL, 0, 0};
    for (index = sentence->keyword + 1; index < sentence->body; index = header_statement_step(statement, index)) {
        if (header_statement_is(statement, index, ":")) {
            break;
        }
        if (header_statement_token(statement, index)->kind == TOKEN_IDENTIFIER) {
            tag = header_statement_text(statement, index);
        }
    }
    return tag;
}

int header_next_declarator(header_reader *reader, const header_sentence *sentence, declarator_range *range) {
    const header_statement *statement = &sentence->tokens;
    range->first = range->count == 0 ? range->first : range->end + 1;
    if (range->first >= statement->count) {
        return 0;
    }
    range->end = header_statement_find(statement, range->first, statement->count, ",");
    if (range->count++ == HEADER_MAXIMUM_LIST) {
        return header_fail(&reader->fault, header_reader_token(reader, sentence->first)->line,
                           "a list holds more than %u names", HEADER_MAXIMUM_LIST);
    }
    return 1;
}

/** The comment right before the declarator that starts at `name`, among what stands from `place` on. */
static source_text comment_before(const header_reader *reader, size_t place, size_t name) {
    source_text found = no_text;
    while (place < name) {
        if (header_follows_line(reader, place) || header_reader_is_kind(reader, place, TOKEN_DIRECTIVE)) {
            found = no_text;
        }
        if (header_reader_is_kind(reader, place, TOKEN_COMMENT)) {
            source_text comment = header_reader_comment(reader, &place, name);
            found = comment.start == NULL || doc_comment_is_trailing(&comment) ? found : comment;
        } else {
            place = header_reader_step(reader, place);
        }
    }
    return header_follows_line(reader, name) ? no_text : found;
}

static source_text comment_after(const header_reader *reader, size_t place, size_t end) {
    while (place < end && !header_reader_is_kind(reader, place, TOKEN_DIRECTIVE)) {
        if (header_trailing_comment_at(reader, place)) {
            return header_reader_comment(reader, &place, end);
        }
        place = header_reader_step(reader, place);
    }
    return no_text;
}

source_text header_declarator_comment(const header_reader *reader, const header_sentence *sentence,
                                      const declarator_range *range) {
    const header_statement *statement = &sentence->tokens;
    size_t name = statement->places[range->first];
    size_t end = range->end + 1 < statement->count ? statement->places[range->end + 1] : sentence->last + 1;
    source_text before = no_text;
    if (range->count > 1) {
        before = comment_before(reader, statement->places[range->first - 1] + 1, name);
    }
    return before.start != NULL ? before : comment_after(reader, name, end);
}

int header_declared_entry(header_reader *reader, const header_sentence *sentence, size_t first, size_t end,
                          int has_type, declared_entry *out) {
    const header_statement *statement = &sentence->tokens;
    header_declarator declarator = header_declarator_read(statement, first, end, has_type);
    parameters_result parameters = PARAMETERS_READ;
    out->is_shown = 0;
    out->is_function = declarator.is_function;
    if (declarator.name == REFERENCE_NONE || declarator.is_ambiguous) {
        if (declarator.is_ambiguous || header_statement_find(statement, first, end, ":") == end) {
            header_add_not_shown(reader->file, header_sentence_text(reader, sentence));
        }
        return 1;
    }
    out->entry = header_new_entry(reader, header_statement_text(statement, declarator.name),
                                  header_sentence_text(reader, sentence), sentence->first);
    if (declarator.parameters != REFERENCE_NONE) {
        parameters = header_parameters_read(statement, declarator.parameters, &out->entry, &reader->fault);
    }
    out->is_shown = parameters == PARAMETERS_READ;
    if (!out->is_shown) {
        free(out->entry.parameters);
    }
    if (parameters == PARAMETERS_HIDDEN) {
        header_add_not_shown(reader->file, header_sentence_text(reader, sentence));
    }
    return parameters != PARAMETERS_REFUSED;
}
