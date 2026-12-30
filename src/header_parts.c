#include "header_parts.h"

#include "doc_comment.h"
#include "memory.h"

static reference_entry *add_part(const part_target *target, reference_entry entry) {
    reference_declaration *declaration = &target->reader->file->declarations[target->declaration];
    entry.depth = target->depth;
    header_count_name(target->reader, &entry.name);
    declaration->parts = memory_make_room(declaration->parts, declaration->part_count, &declaration->part_capacity,
                                          sizeof *declaration->parts);
    declaration->parts[declaration->part_count] = entry;
    return &declaration->parts[declaration->part_count++];
}

static size_t part_count(const part_target *target) {
    return target->reader->file->declarations[target->declaration].part_count;
}

/** The part added last since there were `count` of them, or REFERENCE_NONE. */
static size_t last_since(const part_target *target, size_t count) {
    return part_count(target) > count ? part_count(target) - 1 : REFERENCE_NONE;
}

/** The comment that waits for the part after it, and the part a comment after that belongs to, or REFERENCE_NONE. */
typedef struct {
    source_text pending;
    size_t last;
} part_comments;

static const part_comments no_comments = {{NULL, 0, 0}, REFERENCE_NONE};

/** Reads a comment among parts; returns the place after it. */
static size_t read_part_comment(const part_target *target, size_t place, size_t end, part_comments *comments) {
    reference_declaration *declaration = &target->reader->file->declarations[target->declaration];
    source_text comment = header_reader_comment(target->reader, &place, end);
    if (comment.start != NULL && !doc_comment_is_trailing(&comment)) {
        comments->pending = comment;
    } else if (comment.start != NULL && comments->last != REFERENCE_NONE) {
        header_give_comment(&declaration->parts[comments->last], &comment);
    }
    return place;
}

/** Adds the value at `place`, with what is written up to the `,` after it; returns the place of that. */
static size_t read_value(const part_target *target, size_t place, size_t end, source_text pending) {
    header_reader *reader = target->reader;
    size_t last = place;
    size_t first = place;
    reference_entry entry;
    if (header_reader_is(reader, place + 1, "(")) {
        size_t after = header_reader_step(reader, place + 1);
        header_add_not_shown(reader->file, header_token_range(&reader->tokens, place, after - 1));
        return after;
    }
    for (; place < end && !header_reader_is(reader, place, ","); place = header_reader_step(reader, place)) {
        if (header_reader_is_kind(reader, place, TOKEN_COMMENT)) {
            source_text comment = header_reader_text(reader, place);
            pending = pending.start == NULL && header_trailing_comment_at(reader, place) ? comment : pending;
        } else if (!header_reader_is_kind(reader, place, TOKEN_DIRECTIVE)) {
            last = header_reader_step(reader, place) - 1;
        }
    }
    entry = header_new_entry(reader, header_reader_text(reader, first),
                             header_token_range(&reader->tokens, first, last), first);
    entry.comment = pending;
    entry.is_global = 1;
    add_part(target, entry);
    return place;
}

/** Records what stands where a value has to as not shown; returns the place of the `,` after it. */
static size_t pass_over_value(const part_target *target, size_t place, size_t end) {
    size_t first = place;
    while (place < end && !header_reader_is(target->reader, place, ",")) {
        place = header_reader_step(target->reader, place);
    }
    header_add_not_shown(target->reader->file, header_token_range(&target->reader->tokens, first, place - 1));
    return place;
}

void header_values_read(const part_target *target, size_t place, size_t end) {
    header_reader *reader = target->reader;
    part_comments comments = no_comments;
    while (place < end && reader->fault.text[0] == '\0') {
        comments = header_follows_line(reader, place) ? no_comments : comments;
        if (header_reader_is_kind(reader, place, TOKEN_COMMENT)) {
            place = read_part_comment(target, place, end, &comments);
        } else if (header_reader_is_kind(reader, place, TOKEN_DIRECTIVE)) {
            comments = no_comments;
            place++;
        } else if (header_reader_is(reader, place, ",")) {
            place++;
        } else if (header_reader_is_kind(reader, place, TOKEN_IDENTIFIER)) {
            size_t count = part_count(target);
            place = read_value(target, place, end, comments.pending);
            comments = no_comments;
            comments.last = last_since(target, count);
        } else {
            place = pass_over_value(target, place, end);
            comments = no_comments;
        }
    }
}

/** Reads the members inside a member. Those of one without a name are members of what holds it, as in C. */
static void read_inner_body(const part_target *target, const header_sentence *sentence, int has_name) {
    part_target inner = *target;
    size_t open = sentence->tokens.places[sentence->body];
    size_t close = target->reader->tokens.items[open].partner;
    inner.depth += has_name ? 1 : 0;
    if (header_statement_is(&sentence->tokens, sentence->keyword, "enum")) {
        header_values_read(&inner, open + 1, close);
    } else {
        header_members_read(&inner, open + 1, close);
    }
}

/** Adds a struct without a name inside another for the sake of its comment, under its keyword. */
static void add_unnamed_member(const part_target *target, const header_sentence *sentence, source_text comment) {
    source_text keyword = header_statement_text(&sentence->tokens, sentence->keyword);
    reference_entry entry = header_new_entry(target->reader, keyword, header_sentence_text(target->reader, sentence),
                                             sentence->first);
    entry.comment = comment;
    add_part(target, entry);
}

/** Adds what a statement declares; `last` is the part of its last name, or REFERENCE_NONE when that is not shown. */
static void add_members(const part_target *target, const header_sentence *sentence, source_text comment,
                        size_t *last) {
    declarator_range range = {0, 0, 0};
    int has_body = sentence->body != REFERENCE_NONE;
    *last = REFERENCE_NONE;
    if (has_body) {
        range.first = header_statement_step(&sentence->tokens, sentence->body);
        if (range.first >= sentence->tokens.count &&
            (comment.start != NULL || header_trailing_comment_at(target->reader, sentence->next))) {
            add_unnamed_member(target, sentence, comment);
            *last = part_count(target) - 1;
        }
    }
    while (header_next_declarator(target->reader, sentence, &range)) {
        declared_entry declared;
        header_declared_entry(target->reader, sentence, range.first, range.end, !has_body && range.count == 1,
                              &declared);
        if (declared.is_shown) {
            declared.entry.comment = header_declarator_comment(target->reader, sentence, &range);
            header_give_comment(&declared.entry, &comment);
            add_part(target, declared.entry);
        }
        *last = declared.is_shown ? part_count(target) - 1 : REFERENCE_NONE;
    }
    if (has_body) {
        read_inner_body(target, sentence, range.count > 0);
    }
}

/** Reads one statement among members, or records what has no end before that of the body; returns the place after it. */
static size_t read_member(const part_target *target, size_t place, size_t end, part_comments *comments) {
    header_reader *reader = target->reader;
    header_sentence sentence;
    source_text comment = comments->pending;
    size_t next = end;
    *comments = no_comments;
    if (header_sentence_read(reader, place, end, &sentence)) {
        add_members(target, &sentence, comment, &comments->last);
        next = sentence.next;
    } else {
        header_add_not_shown(reader->file, header_token_range(&reader->tokens, place, end - 1));
    }
    header_sentence_free(&sentence);
    return next;
}

void header_members_read(const part_target *target, size_t place, size_t end) {
    header_reader *reader = target->reader;
    part_comments comments = no_comments;
    while (place < end && reader->fault.text[0] == '\0') {
        size_t lone_end = header_lone_macro_end(reader, place, end);
        comments = header_follows_line(reader, place) ? no_comments : comments;
        if (header_reader_is_kind(reader, place, TOKEN_COMMENT)) {
            place = read_part_comment(target, place, end, &comments);
        } else if (header_reader_is_kind(reader, place, TOKEN_DIRECTIVE) || header_reader_is(reader, place, ";")) {
            comments = no_comments;
            place++;
        } else if (lone_end > place + 1) {
            header_add_not_shown(reader->file, header_token_range(&reader->tokens, place, lone_end - 1));
            comments = no_comments;
            place = lone_end;
        } else {
            place = read_member(target, place, end, &comments);
        }
    }
}
