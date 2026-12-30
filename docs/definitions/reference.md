# Reference

The reference `tarn build` writes of a repo's public surface: one Markdown page for each public file, made from its
declarations and the comments in them. It is generated, never written by hand and never committed, so this file defines
no kind of file a tree may hold; it says what the command reads, what it writes, and what it refuses.

- **For:** a reference that cannot differ from the code, since nobody writes it a second time.
- **Reader:** whoever writes the comments of a public file, and whoever runs `tarn build` in a repo's CI.
- **Kind:** current.

## The surface

`docs/tarn.json` names the public files, each by its path from the repo's root:

```json
{ "surface": ["include/pond.h", "include/pond/fish.h"] }
```

1. A path is relative, without `.` or `..` and without a part that ends in a dot, and holds only letters, digits and
   `._+-/`. No link in the file system is followed in any part of a path below the repo's root or the output folder,
   neither to read nor to write. The order of the list is the order of the index.
2. Only C headers (`.h`) are read so far.
3. `tarn build` reads no other member of the file. The file stands beside `docs/VERSION` and nowhere else, and like that
   one it is no child its README lists.

## The commands

- `tarn build --output <folder> [<repo root>]` writes `<folder>/reference/README.md`, which lists the pages, and one
  page for each file: `include/pond/fish.h` becomes `reference/pond/fish.md`. A page is written beside the one of
  before, as `<page>.new`, and then takes its name; a file of that name is replaced. None is removed, so an empty folder
  is given for a clean build. When one file is refused, nothing is written. The output folder itself may be a link and
  is followed.
- `tarn build --check [<repo root>]` writes nothing and judges the comments, for a repo's CI. It makes no page, so it
  does not refuse what is only too large for one.

Both exit 0 when nothing is refused, 1 when something is and 2 on bad usage. The same files give the same bytes on every
system: line ends do not count, and a page holds no date and no version.

## What a page shows

1. An overview first: every item, linked, with the first sentence of its comment, as functions, types, constants and
   macros, and variables, each in the file's order.
2. Every function, struct, enum, typedef, macro and variable, in the file's order, as it is written. No compiler and no
   preprocessor is run. A declaration under a condition names it. Several declarations of one name are one item: one
   block holds them all with the lines of their conditions as written, and a comment they share is shown once.
3. The anchor of an item is its name, of an enum value its name, and of a member `<item>.<member>`. It stands in the
   page as `<a id="...">`, so it does not depend on how a host makes anchors from headings.
4. A documentation comment is `/** */`, `/*! */`, `///` or `//!`, before what it documents, or after it when it begins
   with `<`. One after a name belongs to the last name at the depth of brackets where it stands. No comment crosses a
   line of the preprocessor or a branch that is left out. One with `@file` is about the whole file, and one that holds
   nothing but its own marks is none.
5. A `@word` opens a part of the comment when it begins a line or follows a space, unless it stands between backticks:
   an indented code block does not shield it. `@param`, `@return` and `@file` have a meaning; any other word is shown
   under its own name. What `@p`, `@c` or `@ref` names, and what stands between `@code` and `@endcode`, is code. A later
   line of a `@return` that opens with one word and a colon, as `Water: any.`, is a paragraph of its own, as written.
6. Paragraphs, lists, code spans and code blocks of a comment are kept. Everything else is shown as it is written, so no
   comment can open HTML or a link of its own, but for an `https:` address.
7. A name of the surface becomes a link: in a code span of its own, before a `(`, and in prose when it does not look
   like an ordinary word (it holds `_`, a digit or a capital after the first letter).
8. What the reader cannot show stands at the end of the page under "Not shown", with its line: what only a macro names,
   a branch under `#if 0` or for C++ alone, a `#undef`, a struct that is only announced, a documentation comment that
   belongs to nothing, is longer than its limit or holds a byte that is not UTF-8, and a declaration that is no C as it
   stands or can be read in two ways. A member without a comment is seen in the code of its struct and is not listed
   again.
9. The include guard is no condition. A `#define` in the first condition of the file is one when the condition asks for
   its name, has no other branch and holds more than it; one with a value must also hold the rest of the file. Otherwise
   it is a constant with a value another file may have given it.

## What the check refuses

| rule | what it finds |
|---|---|
| `item-without-comment` | an item none of whose declarations has a documentation comment |
| `param-names-nothing` | a `@param` that names no parameter of any declaration its comment serves |
| `header-unreadable` | brackets, conditions, strings or comments that do not close, code that is not UTF-8, or a header past a limit, at the line of the first fault |
| `too-many-steps` | a file whose check or page takes more than its size allows, at the declaration reached |
| `page-too-large` | a file whose page grows past its limit, at the declaration reached |
| `surface-too-large` | a surface past a limit, at the file with which it is |

It warns, and the exit code stays 0, of:

| rule | what it finds |
|---|---|
| `param-missing` | parameters without `@param`, on whatever has a comment (a function, a macro, a pointer to a function): one line for each header, with how many there are and the first of them |
| `param-repeated` | a second `@param` of one parameter |
| `param-unnamed` | a parameter without a name, which no `@param` can name |
| `part-without-comment` | a member or value without a comment that its item's comment does not name in a code span |
| `not-shown` | what stands under "Not shown" |

A comment belongs to one declaration: one written over a group documents the first alone.

## Limits

A surface holds at most 4,096 files, 64 MiB of headers and 256 MiB of pages; a header at most 2 MiB and 131,072 names, a
comment 64 KiB, and a page 32 MiB. Brackets and conditions nest at most 64 deep, and one declaration has at most 256
names and 256 parameters. Judging a file and writing its page may each take 512 steps for every byte of it and a million
more, a step being about one byte read or written again. They are counted, not timed, so the same file is refused
everywhere.

A declaration whose brackets open in one branch of a condition and close in another is refused, since reading it takes a
preprocessor.

Without a preprocessor some declarations can be read in two ways, since a macro looks like a word or a call. Brackets
are those of a function when they are `(void)`, or when one parameter in them has a type word or a `*`; what follows
them is then an attribute. One that still has two readings stands under "Not shown":

| written | the two readings | what makes it one |
|---|---|---|
| `API pond p(other);` | a function `p`, or a variable `pond` with a macro after it | a named parameter: `p(other by)` |
| `pond p(int) LAST;` | a function `p`, or a variable `LAST` with macros before it | a named parameter |
| `API EXPORT(int) p(int);` | a function `p`, or a function `EXPORT` with a macro after it | a named parameter |
| `EXPORT(pond)(p);` | a function `pond`, or a variable `p` of a type `EXPORT` makes | a named parameter |
| `extern int p LAST;` | `LAST` or `p` is the name | no macro there |
| `struct pond { ... } PACKED;` | a variable, or a macro (`PACKED` alone is not shown) | the macro before the name of the struct |

These are read wrong, since they look like something far more common:

| written | read as | what helps |
|---|---|---|
| `int WRAP(int) p(int);` | a function `WRAP` with an attribute after it | a named parameter: `p(int by)` |
| `int (p LAST)(int by);` | a function `LAST`, as in `void (CALL p)(int by)` | the macro before the name |
| `extern int p[4] ALIGNED(double);` | a function `ALIGNED` | the macro before the type |
| `API int p GUARDED_BY(struct lock *);` | a function `GUARDED_BY` | nothing; with `GUARDED_BY(lock)` it is "Not shown" |
| `int p(pond) ACQUIRE(struct lock *);` | a function `ACQUIRE` | a named parameter: `p(pond by)` |
| `extern int NOTHROW (p (int a, int b));` | a function `NOTHROW` | the macro after the list |

`--output` says nothing of them. `--check` warns `param-unnamed` where the brackets taken for the parameters hold a type
without a name, so of all but the second, and refuses none.

Brackets with a named parameter, or `...`, are always read as those of the function, though a macro could be given the
same. Of two words after a type in a parameter (`int IN by`) the last is taken for the name. A macro that changes what
follows it cannot be seen at all: `POND_API` that stands for `static`, or a word that stands for a whole type.
