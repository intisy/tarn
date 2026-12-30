#ifndef TARN_HEADER_DECLARATOR_H
#define TARN_HEADER_DECLARATOR_H

#include "header_tokens.h"

/** The tokens of one declaration that say what it declares, by their places in the header: no comment, no attribute. */
typedef struct {
    const header_tokens *tokens;
    size_t *places;
    size_t count;
    size_t capacity;
} header_statement;

void header_statement_add(header_statement *statement, size_t place);
const lexer_token *header_statement_token(const header_statement *statement, size_t index);
int header_statement_is(const header_statement *statement, size_t index, const char *text);
/** Whether the word at an index is `struct`, `union` or `enum`. */
int header_is_aggregate_word(const header_statement *statement, size_t index);
/** The index after the token at `index`, or after its whole group when it opens a bracket. */
size_t header_statement_step(const header_statement *statement, size_t index);
/** The first `text` in [first, end) outside brackets, or `end`. */
size_t header_statement_find(const header_statement *statement, size_t first, size_t end, const char *text);

/** Whether a word is one C itself puts into a type or before it. */
int header_is_type_word(const lexer_token *token);

/** What one declarator declares, by indexes into its statement; REFERENCE_NONE where there is none. */
typedef struct {
    size_t name;
    /** The `(` of the parameters of a function, or of what a pointer to one points at. */
    size_t parameters;
    int is_function;
    /**
     * 1 when a word or brackets in it may be a macro as well as what is declared, and nothing written tells which.
     * `name` is then the likelier one where only words are in doubt, and none where brackets are.
     */
    int is_ambiguous;
} header_declarator;

/**
 * Reads the declarator in [first, end). `has_type` is 1 when its type stands before it in the same range, so that a
 * lone word there is the type and not the name.
 */
header_declarator header_declarator_read(const header_statement *statement, size_t first, size_t end, int has_type);

typedef enum { PARAMETERS_READ, PARAMETERS_HIDDEN, PARAMETERS_REFUSED } parameters_result;

/**
 * Reads the parameters of the `(` at an index into an entry. They are hidden when a macro takes them as one argument or
 * one of them can be read in two ways, and refused, in the fault, past HEADER_MAXIMUM_LIST.
 */
parameters_result header_parameters_read(const header_statement *statement, size_t opening, reference_entry *entry,
                                         header_fault *fault);
/** Appends one parameter; returns 0, in the fault, when that is one too many. */
int header_add_parameter(reference_entry *entry, source_text name, header_fault *fault);

#endif
