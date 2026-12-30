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

1. A path is relative, without `.` or `..`, and holds only letters, digits and `._+-/`. No link in the file system is
   followed. The order of the list is the order of the index.
2. Only C headers (`.h`) are read so far.
3. `tarn build` reads no other member of the file. The file stands beside `docs/VERSION` and nowhere else, and like that
   one it is no child its README lists.

## The commands

- `tarn build --output <folder> [<repo root>]` writes `<folder>/reference/README.md`, which lists the pages, and one page
  for each file: `include/pond/fish.h` becomes `reference/pond/fish.md`. A page of before is replaced and none is
  removed, so an empty folder is given for a clean build. When one file cannot be read, nothing is written.
- `tarn build --check [<repo root>]` writes nothing and judges the comments, for a repo's CI.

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
   with `<`. One with `@file` is about the whole file.
5. A `@word` opens a part of the comment when it begins a line or follows a space, unless it stands between backticks: an
   indented code block does not shield it. `@param`, `@return` and `@file` have a meaning; any other word is shown under
   its own name. A later line of a `@return` that opens with one word and a colon, as `Water: any.`, is a paragraph of
   its own, as written.
6. Paragraphs, lists, code spans and code blocks of a comment are kept. Everything else is shown as it is written, so no
   comment can open HTML or a link of its own, but for an `https:` address.
7. A name of the surface becomes a link: in a code span of its own, before a `(`, and in prose when it does not look like
   an ordinary word (it holds `_`, a digit or a capital after the first letter).
8. What the reader cannot show stands at the end of the page under "Not shown", with its line: what only a macro names, a
   branch under `#if 0` or for C++ alone, a `#undef`, a struct that is only announced, a documentation comment that
   belongs to nothing, and a declaration that can be read in two ways. A member without a comment is seen in the code of
   its struct and is not listed again.

## What the check refuses

| rule | what it finds |
|---|---|
| `item-without-comment` | an item none of whose declarations has a documentation comment |
| `param-names-nothing` | a `@param` that names no parameter |
| `header-unreadable` | a broken header, or one past a limit, at the line of the first fault |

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

A header holds at most 2 MiB, a comment 64 KiB, and a page 32 MiB. Brackets and conditions nest at most 64 deep, and one
declaration has at most 256 names and 256 parameters. A declaration whose brackets open in one branch of a condition and
close in another is refused, since reading it takes a preprocessor.

Without a preprocessor some declarations can be read in two ways, since a macro looks like a word or a call. One is shown
only when a single reading fits, and stands under "Not shown" otherwise:

| written | the two readings | what makes it one |
|---|---|---|
| `API EXPORT(int) p(int);` | a function `p`, or a function `EXPORT` with a macro after it | a named parameter: `p(int by)` |
| `API pond p(other);` | a function `p`, or a variable `pond` with a macro after it | a named parameter |
| `EXPORT(pond)(p);` | a function `pond`, or a variable `p` of a type `EXPORT` makes | a named parameter |
| `extern int p LAST;` | `LAST` or `p` is the name | no macro there |
| `struct pond { ... } PACKED;` | a variable, or a macro (`PACKED` alone is not shown) | the macro before the name of the struct |

Brackets with a named parameter, or `...`, are always read as those of the function, though a macro could be given the
same. Of two words after a type in a parameter (`int IN by`) the last is taken for the name. A macro that changes what
follows it cannot be seen at all: `POND_API` that stands for `static`, or a word that stands for a whole type.
