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
3. `tarn build` reads no other member of the file, and no other command reads the file.

## The commands

- `tarn build --output <folder> [<repo root>]` writes `<folder>/reference/README.md`, which lists the pages, and one page
  for each file: `include/pond/fish.h` becomes `reference/pond/fish.md`. A page of before is replaced and none is
  removed, so an empty folder is given for a clean build. When one file cannot be read, nothing is written.
- `tarn build --check [<repo root>]` writes nothing and judges the comments, for a repo's CI.

Both exit 0 when nothing is refused, 1 when something is and 2 on bad usage. The same files give the same bytes on every
system: line ends do not count, and a page holds no date and no version.

## What a page shows

1. Every function, struct, enum, typedef, macro and variable, in the file's order, as it is written. No compiler and no
   preprocessor is run. A declaration under a condition names it, and several declarations of one name stand under one
   heading.
2. The anchor of an item is its name, of an enum value its name, and of a member `<item>.<member>`. It stands in the
   page as `<a id="...">`, so it does not depend on how a host makes anchors from headings.
3. A documentation comment is `/** */`, `/*! */`, `///` or `//!`, before what it documents, or after it when it begins
   with `<`. One with `@file` is about the whole file.
4. A `@word` opens a part of the comment when it begins a line or follows a space, unless it stands between backticks: an
   indented code block does not shield it. `@param`, `@return` and `@file` have a meaning; any other word is shown under
   its own name.
5. Paragraphs, lists, code spans and code blocks of a comment are kept. Everything else is shown as it is written, so no
   comment can open HTML or a link of its own, but for an `https:` address.
6. A name of the surface becomes a link: in a code span of its own, before a `(`, and in prose when it does not look like
   an ordinary word (it holds `_`, a digit or a capital after the first letter).
7. What the reader cannot show stands at the end of the page under "Not shown", with its line: what only a macro names, a
   branch under `#if 0` or for C++ alone, a `#undef`, a struct that is only announced, and a documentation comment that
   belongs to nothing. A member without a comment is seen in the code of its struct and is not listed again.

## What the check refuses

| rule | what it finds |
|---|---|
| `item-without-comment` | an item none of whose declarations has a documentation comment |
| `param-missing` | a parameter without `@param`, on whatever has a comment: a function, a macro, a pointer to a function |
| `param-names-nothing` | a `@param` that names no parameter |
| `param-repeated` | a second `@param` of one parameter |
| `param-unnamed` | a parameter without a name, which no `@param` can name |
| `header-unreadable` | a broken header, or one past a limit, at the line of the first fault |

It warns of `part-without-comment` (a member or value without a comment that its item's comment does not name in a code
span) and of `not-shown`. A comment belongs to one declaration: one written over a group documents the first alone.

## Limits

A header holds at most 2 MiB, a comment 64 KiB, and a page 32 MiB. Brackets and conditions nest at most 64 deep, and one
declaration has at most 256 names and 256 parameters. A declaration whose brackets open in one branch of a condition and
close in another is refused, since reading it takes a preprocessor. A macro before a type or a function is shown as
written and is not taken for its name.
