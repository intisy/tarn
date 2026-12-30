#ifndef TARN_REFERENCE_H
#define TARN_REFERENCE_H

#include "text_builder.h"

#include <stddef.h>

/**
 * What one public file declares, as it is written there. No part of this model knows the language it was read from, and
 * whoever writes pages or judges comments knows this model alone.
 */

/** A piece of the file's text; `start` is NULL when there is none. */
typedef struct {
    const char *start;
    size_t length;
    /** 1-based line of its first character. */
    size_t line;
} source_text;

typedef enum {
    REFERENCE_FUNCTION,
    /** A type with members: a struct, a class, an interface or a trait. */
    REFERENCE_RECORD,
    REFERENCE_ENUM,
    REFERENCE_TYPE,
    REFERENCE_CONSTANT,
    REFERENCE_VARIABLE
} reference_kind;

#define REFERENCE_NONE ((size_t)-1)

/** One condition a declaration stands under, as it is written: a `#if`, or an attribute that says the same. */
typedef struct {
    source_text opening;
    /** What opens a later branch of it, as `#else`; no text in the first. */
    source_text branch;
    /** What ends the whole condition, as `#endif`; no text in a language that ends it with the declaration. */
    source_text closing;
    /** The branch before this one, or REFERENCE_NONE. */
    size_t previous;
    /** The condition around this one, or REFERENCE_NONE. */
    size_t outer;
} reference_condition;

/** Something with a name: an item, a member of a type or a value of an enum. */
typedef struct {
    source_text name;
    source_text declaration;
    source_text comment;
    /** The innermost condition it stands under, or REFERENCE_NONE. */
    size_t condition;
    /** One name for each parameter; an unnamed one has no length and stands on its line. */
    source_text *parameters;
    size_t parameter_count;
    size_t parameter_capacity;
    /** 1 when `...` ends the parameters. */
    int is_variadic;
    /** How many types inside the item hold a member; 0 for the item itself and its own members. */
    size_t depth;
    /** 1 for a part whose name is known without that of its item, as a value of an enum in C is. */
    int is_global;
} reference_entry;

/** One declaration of an item, with the members or values written inside it. */
typedef struct {
    reference_kind kind;
    reference_entry entry;
    /** 1 for an item without a name, as `enum { A }`; its `name` is then the word it is written with. */
    int is_anonymous;
    reference_entry *parts;
    size_t part_count;
    size_t part_capacity;
    /** The next declaration of the same name in this file, or REFERENCE_NONE. */
    size_t next;
    /** 1 for the first declaration of its name, where the item stands on the page. */
    int is_first;
} reference_declaration;

/**
 * Writes a declaration as a reader wants to see it, without its comments: an item with its lines, a part on one line and
 * without what stands in its own braces.
 */
typedef void (*reference_code_writer)(const source_text *declaration, int is_part, text_builder *out);

/** One public file as read. It owns `content`, which every source_text points into. */
typedef struct {
    char *path;
    /** What a code block of its language is marked with. */
    const char *language;
    reference_code_writer write_code;
    char *content;
    size_t length;
    /** What the file says of itself. */
    source_text comment;
    reference_declaration *declarations;
    size_t declaration_count;
    size_t declaration_capacity;
    reference_condition *conditions;
    size_t condition_count;
    size_t condition_capacity;
    /** Every text of the file that declares something, or documents it, and is in no declaration above; by place. */
    source_text *not_shown;
    size_t not_shown_count;
    size_t not_shown_capacity;
} reference_file;

void reference_file_free(reference_file *file);

/**
 * How much one stage may do with one file, in steps of about one byte looked at or written. It grows with the file, so
 * that only work done again for each of many names can use it up, and is the same on every machine, as no time is.
 */
typedef struct {
    size_t taken;
    size_t limit;
} reference_work;

reference_work reference_work_for(const reference_file *file);
/** Takes steps; returns 0 when they are more than were left. */
int reference_work_take(reference_work *work, size_t steps);
source_text source_text_from(const char *start, size_t length, size_t line);
/** The first comment among the declarations of one name, which speaks for all of them; no text when none has one. */
source_text reference_item_comment(const reference_file *file, const reference_declaration *first);
/** Whether two pieces of text are the same, wherever they stand. */
int source_text_equal(const source_text *left, const source_text *right);
int source_text_is(const source_text *text, const char *expected);
/** Orders by bytes, a shorter text before a longer one it begins. */
int source_text_compare(const source_text *left, const source_text *right);
/** Sorts texts for source_text_find. */
void source_text_sort(source_text *texts, size_t count);
/** The place of the first text equal to `wanted` among sorted ones, or REFERENCE_NONE. */
size_t source_text_find(const source_text *sorted, size_t count, const source_text *wanted);
/** The text on one line, each run of spaces one space, cut with `...` past SOURCE_TEXT_SUMMARY bytes; a new string. */
char *source_text_summary(const source_text *text);
#define SOURCE_TEXT_SUMMARY 80u
/** Whether a character can stand in a name: a letter, a digit or `_`. */
int source_text_is_name_part(char character);
int source_text_is_blank(char character);
/** Whether a character is a blank or ends a line. */
int source_text_is_space(char character);

/** A public name and the file it is declared in, by its place among the files. */
typedef struct {
    source_text name;
    size_t file;
} reference_name;

typedef struct {
    reference_name *names;
    size_t count;
} reference_names;

/** Every item and every enum value of the files, sorted for reference_names_find. The files must outlive it. */
void reference_names_collect(const reference_file *files, size_t file_count, reference_names *out);
/** The place of the file declaring a name, `own_file` when it does, or REFERENCE_NONE. */
size_t reference_names_find(const reference_names *names, const source_text *name, size_t own_file);
void reference_names_free(reference_names *names);

#endif
