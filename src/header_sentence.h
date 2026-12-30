#ifndef TARN_HEADER_SENTENCE_H
#define TARN_HEADER_SENTENCE_H

#include "header_declarator.h"

/** Text that declares nothing, or declares only that a struct of a name exists. */
typedef struct {
    source_text text;
    source_text name;
} passed_text;

typedef struct {
    reference_file *file;
    header_tokens tokens;
    header_fault fault;
    /** The documentation comment that waits for what it documents. */
    source_text pending;
    /** The declaration read last, to which a comment after it belongs, or REFERENCE_NONE. */
    size_t last_declaration;
    size_t name_count;
    passed_text *passed;
    size_t passed_count;
    size_t passed_capacity;
} header_reader;

/** One statement, and where it leads. */
typedef struct {
    header_statement tokens;
    size_t first;
    size_t last;
    /** The place after it. */
    size_t next;
    /** The braces of the struct, union or enum it defines, as an index into its tokens, or REFERENCE_NONE. */
    size_t body;
    size_t keyword;
} header_sentence;

const lexer_token *header_reader_token(const header_reader *reader, size_t place);
/** Whether the token at a place is `text`; no token stands past the end. */
int header_reader_is(const header_reader *reader, size_t place, const char *text);
int header_reader_is_kind(const header_reader *reader, size_t place, token_kind kind);
source_text header_reader_text(const header_reader *reader, size_t place);
/** The place after the token at `place`, or after its whole group when it opens a bracket. */
size_t header_reader_step(const header_reader *reader, size_t place);

/** Counts one more declared name; the header is refused at it past HEADER_MAXIMUM_NAMES. */
void header_count_name(header_reader *reader, const source_text *name);

/** Notes text that is left out of the page on purpose; `name` is that of the struct it announces, or no text. */
void header_pass_over(header_reader *reader, source_text text, source_text name);

/** Whether a comment documents anything; one past HEADER_MAXIMUM_COMMENT_BYTES, or with a byte
 * that is not UTF-8, is left out. */
int header_is_documentation(const source_text *comment);
/**
 * Reads the comment at `*place`; documentation that runs over several `///` lines is one comment. Returns no text for
 * one that documents nothing.
 */
source_text header_reader_comment(const header_reader *reader, size_t *place, size_t end);
/** Whether a line that is no part of the declarations stands right before a token, which no comment crosses. */
int header_follows_line(const header_reader *reader, size_t place);
/** Whether a comment that belongs to what stands before it follows at a place. */
int header_trailing_comment_at(const header_reader *reader, size_t place);
/** Gives an entry its comment unless it has one. */
void header_give_comment(reference_entry *entry, const source_text *comment);
/** The place after a macro nothing after it goes on from, or `place` when none stands there. */
size_t header_lone_macro_end(const header_reader *reader, size_t place, size_t end);

/** Reads from `place` through the `;` or the function body that ends the statement; 0 when neither stands before `end`. */
int header_sentence_read(header_reader *reader, size_t place, size_t end, header_sentence *sentence);
void header_sentence_free(header_sentence *sentence);
source_text header_sentence_text(const header_reader *reader, const header_sentence *sentence);
/** The name between the keyword of a struct and its braces, past whatever a macro adds before it, or none. */
source_text header_sentence_tag(const header_sentence *sentence);
source_text header_statement_text(const header_statement *statement, size_t index);
/** An entry under the condition of the token at `place`, with no comment yet. */
reference_entry header_new_entry(const header_reader *reader, source_text name, source_text declaration, size_t place);

/** The declarator of a statement that is being read; starts at 0, or at the first one after the braces. */
typedef struct {
    size_t first;
    size_t end;
    size_t count;
} declarator_range;

/** Goes on to the next declarator; returns 0 after the last. Those past HEADER_MAXIMUM_LIST are recorded as not shown. */
int header_next_declarator(header_reader *reader, const header_sentence *sentence, declarator_range *range);

/** The comment one declarator has inside its statement: right before its name, or after it and opened with `<`. */
source_text header_declarator_comment(const header_reader *reader, const header_sentence *sentence,
                                      const declarator_range *range);

typedef struct {
    reference_entry entry;
    /** 0 when no name could be read, and the entry holds nothing. */
    int is_shown;
    int is_function;
} declared_entry;

/** Reads the declarator in [first, end) of a statement, or records the statement as not shown. */
void header_declared_entry(header_reader *reader, const header_sentence *sentence, size_t first, size_t end,
                           int has_type, declared_entry *out);

#endif
