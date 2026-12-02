---
name: tarn
description: Ask tarn about a project before reading its code, and read and write docs under the tarn standard. Use for any question about how a project under an indexed root is built or why, when a repo or org has a docs/VERSION or a root VERSION reading "tarn <n>", when asked where a doc belongs, or when tarn check reports refusals.
---

# Docs under the tarn standard

The standard is defined in `docs/definitions/` of `intisy/tarn`, one file per kind of file a docs tree may hold
(https://github.com/intisy/tarn/tree/main/docs/definitions). Those files are the rules; this skill only says which one
to open. When a rule here and a definition seem to differ, the definition wins.

## Installing

Copy this `skill/` folder into your agent's skills directory under the skill's name, for Claude Code
`~/.claude/skills/tarn/`, so the folder holds `SKILL.md`. Nothing else is needed; the checker is built separately (see
Checking).

## Asking before reading

For a question about a project, ask `tarn` before opening any file:

1. Run `tarn ask --json "<the question in its own words>"`. Its `scope` says which orgs and repos answered, at which
   branch, and how old the last fetch is; carry that with every fact you use. `read as` says which shape the words
   were read as, the cue that let it run one, and `instead`, the typed command for the same question: plain words
   run a shape only with a repo's whole key or a name written as code, so when `read as` says `unrouted`, run the
   `instead` command for the facts. A `shape` item counts what its shape found and says what it does not read (the languages the
   identifier index leaves out, or that file writes and reads come from CMake only); the `fact` items under it (or
   `file` items, for `uses`), and items of kind `task` and `purpose`, are facts: use them as given, with where they
   were read (`at`). A `faq` item is an FAQ entry the question matches, with the sections it links to under it.
   Items of kind `section` are ranked docs; read them in rank order and stop at the first that answers. A `shape`
   item saying a fact kind is not built, or a `gap` item, means there are no such facts: say so rather than guess.
2. Descend with `tarn show <name>`: every line ends in a name to show next (an org, a repo, a folder, a file, or
   `<file>:<line>` for a section), and `tarn open <name>` prints the path to read.
3. For exact structure use `tarn query '<subject> <kind>[*] <object> [<column>=<value> ...]'`, whose answers are
   `match` items; a pattern naming an unknown kind is refused with the list of kinds.
4. Open code only when the docs and facts stop, starting at any fact with `resolution` `computed`: its object is the
   expression as written (`${CMAKE_BINARY_DIR}/version.h`), and its `at` is the `<file>:<line>` that computes it.
5. When code answered what the docs did not say, propose the doc change in the repo that owns the answer, and add the
   question to the project's FAQ where the global FAQ rule says to.

The scope defaults to the org of the working directory; give `--all`, `--org <org>` or `--repo <repo>` for another.
An empty index is built once with `tarn index --root <the folder holding the orgs>`, which is remembered; the session
hook keeps the working repo's index current, and `tarn index --fetch` reads the remotes first.

## Reading

Start at the top README of the tree and descend: each README names its children, so open the one child that can hold
the answer and stop at the first level that gives it. Which file is the top, and when a tree counts as following the
standard, is in `version.md`; the shape of every README is in `folder-readme.md`; the bottom of a repo, the source
mirror, is in `source.md`; when a link into another repo or org may be followed is in `category.md`.

## Writing

Find the kind of the file first, then open its definition and follow it:

- a README, and the one accepted form of its child lines: `folder-readme.md`;
- prose in a category folder, and the size budget: `category.md`;
- the doc of a source folder: `source.md`;
- a generated block (never edit one by hand; fix its source and run the writer): `generated.md`;
- queue, decisions, handoff, FAQ, rules, plans, specs and records, and which tree may hold them: `records.md` and the
  definition named after each.

A file whose kind has no definition is not allowed in a docs tree.

## Checking

Build `tarn` from `intisy/tarn` (`cmake -S . -B build && cmake --build build`) and run `tarn check` on the repo root; the
usage it prints on a bad argument lists its options, and the definitions describe what each rule it reports means. Each line reads `refused|warned <path>:<line> <rule> <text>`; fix every
`refused` before finishing.
