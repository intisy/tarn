# Index

The index `tarn` builds of every org, sub-org and repo under a root: how it finds them, what it holds, where it lives,
and how a question is put to it. It is generated, never written by hand and never committed, so this file defines no
kind of file a tree may hold; it says what the commands that read the index can and cannot answer.

- **For:** answering a structural question nobody wrote a doc for (which repos call a workflow, which files a build
  writes, who uses a name) exactly, offline and without AI, and leading a how-or-why question to the section that
  explains it.
- **Reader:** a person or an agent running `tarn index`, `map`, `show`, `open`, `ask`, `query` and `gaps`, and whoever grades their answers.
- **Kind:** current.

## The folder convention

tarn finds the tree from the disk and the remotes, and an org's repos from naula; it reads no file whose format
another project defines, and never calls a provider's API.

1. The root is the folder given by `--root`, which tarn remembers in its config file for every later command; without
   one, the nearest ancestor of the working folder, outside every checkout, with a grouping child that holds checkouts.
2. A repo is a folder holding `.git` (a folder, or a worktree's file). Its contents are not walked for further repos:
   a checkout inside a checkout (`siblings/`, a data folder, a vendored clone) is a nested checkout, never a repo.
3. A grouping folder is any other folder on the way from the root to a repo. A folder whose name starts with `.` is
   skipped.
4. Every direct grouping child of the root is an org, whatever its repos' accounts are. A checkout directly under the
   root is a repo that belongs to no org, unless it holds further checkouts (a superproject): then it is an org named
   after its folder, and its own checkout is one of that org's repos. There is no org named after the root itself.
5. Below an org, a grouping folder is a sub-org when it holds an org docs tree (a repo whose root `VERSION` reads
   `tarn <n>`) or its name equals, ignoring case, the host account of a repo inside it; any other is a group of its
   nearest enclosing org or sub-org.
6. What is not on disk comes from naula: `tarn index --fetch` runs `naula repos <org> --json --root <root>` for every
   org, an optional external program found as git is, and a listed repo with no checkout is shown as `not on disk`
   under the org whose checkouts use its account. naula lists each account of the org through its provider modules
   with the user's own git credentials and merges the repos by id; tarn holds no credential and reads no host itself.
   An org naula cannot list keeps its previous listing, and without naula tarn says once that it cannot list the
   orgs. A repo not on disk has no purpose sentence, since tarn reads no host's files.
7. A link (a junction or a symbolic link) is never followed, so a repo is never reached twice; a repo is one repo by
   its root commit and its remote, however many checkouts it has.
8. A repo with a grouping folder named `vendor` anywhere on its path is vendored, someone else's code: listed with its
   remote and never read.

A tree that does not follow the convention degrades rather than failing: a root whose children are repos holds repos
of no org (rule 4), a repo with no remote is placed by its folder, a repo whose account differs from its folder's is
kept where its folder puts it and marked `account differs`, and `show` on any folder says which rule placed it.

## What it holds, and where

1. One SQLite file, `index.sqlite`, in tarn's cache place: `%LOCALAPPDATA%\tarn\cache` on Windows,
   `~/Library/Caches/tarn` on macOS, `$XDG_CACHE_HOME/tarn`, else `~/.cache/tarn`, on Linux, with `TARN_CACHE`
   overriding. The remembered root is one line in `config` in the machine-state place by the same rule, with
   `TARN_STATE` overriding. Deleting the index loses nothing; a store of another schema, or one written by readers
   that yielded other rows from an unchanged file, is deleted and built again.
2. Each repo is read at its development branch and its default branch from the remote refs of the last fetch, else
   from the local branch of that name, else `HEAD`; never from the working tree, which is only marked dirty. A read
   command reads the refs of the repos in scope first and indexes again those that moved, so an answer is never older
   than the local refs, and its first line states the scope, the branch and the fetch times. `tarn index --fetch`
   fetches first, and names every repo whose fetch failed; that repo is read at the refs it had, never silently.
3. A repo is written in one transaction, so an interrupted index leaves every repo fully old or fully new, and of a
   repo whose refs moved only the files whose blob changed are read again.
4. Every fact carries its repo, branch, commit, file, line and the extractor that read it.
5. `tarn index --exclude <glob>` (repeatable) leaves out every file whose `<repo>/<path>` the glob matches, from
   that index and every later read, until `--exclude` or `--exclude-none` replaces the globs; a change of globs reads
   every repo again. The proof uses it to keep its own question records out of what it grades.
6. `tarn check` never opens this index. It builds its own of the one repo it checks, in a new folder under the
   system's temporary folder, and deletes it afterwards (see `category.md`).

## Fact kinds

A fact kind is a named relation with typed columns, emitted by an extractor while a repo is read. The kinds built:

- `calls-workflow` (`workflow`, `ref`, `inputs`) and `reads-env` (`variable`, `passed_to`): from the `.yml` and
  `.yaml` files directly in `.github/workflows/`. A `reads-env` variable is an `env:` key, or the name of a secret or
  variable a `${{ secrets.X }}` or `${{ vars.X }}` passes under `env:`, `with:` or a reusable call's `secrets:`;
  `passed_to` is the reusable workflow or action the same job or step `uses:`, when it has one.
- `pins` (`target`, `pinned`, `path`, `note`, `resolution`): from CMake (`FetchContent_Declare` with its `GIT_TAG`,
  `add_subdirectory` of a sibling checkout, whose commit lives in a file tarn does not read and is said so), from
  `package.json` git dependencies and from `.gitmodules` with the commit each submodule records. A CMake variable the
  file determines is replaced first: one `set` once (a `CACHE` default included) where the use cannot miss it, one a
  function or macro the file defines hands back, and a parameter of the function the use sits in, read at each call
  in the file. A folder still built by a variable is `computed`.
- `writes-file` and `reads-file` (`target`, `resolution`, `place`, `builder`, `via`): from CMake, by the sink table
  below.
- `references` (`identifier`): every identifier of every code file in the languages below, posted once per file, and
  in CMake each name inside a generator expression (`$<TARGET_OBJECTS:name>`), quoted or not.

Adding a kind is one extractor file under `src/extractors/` and one line of `src/kinds.def`, and no other change: the
build collects the extractors by a glob and generates the tables, the registry, the pattern vocabulary and the JSON
names from that list.

## The sink table

`files written` and `files read` are answered from these constructs, and from no others:

| Language | Writes | Reads |
|---|---|---|
| CMake (`CMakeLists.txt`, `.cmake`) | `file(WRITE ...)`, `file(APPEND ...)`, `file(CONFIGURE OUTPUT ...)`, the `DESTINATION` of `file(COPY ...)` and `file(INSTALL ...)`, the destination of `file(COPY_FILE ...)`, the output of `configure_file` | `file(READ ...)`, `file(STRINGS ...)`, the sources of `file(COPY ...)`, `file(INSTALL ...)` and `file(COPY_FILE ...)`, the input of `configure_file` |

A path left as literals once the variables the file determines are replaced is reported exact; any other is reported
`computed at <file>:<line>` with its expression as written (`computed_at` and `expression` in JSON), never guessed
and never dropped. C, TypeScript and shell are not extracted: the semantic extractors and path following were measured
not to pay (35 of 100 write sites resolved, below the half the plan asked), so a C, TypeScript or shell write is in no
answer, and the answer says CMake only.

`files written` groups the sites by resolved target, each group naming the repos and orgs that write it and those that
read it; a computed site is a group of its own. A site in a file under a folder named `test`, `tests` or `testing` is a
test's and is left out, and counted, unless `--tests` asks for it. Every language of a repo in scope other than CMake,
counted from the repo's tracked files whether tarn reads them or not, is listed as `not extracted (<language>)` with
its repos.

## Languages

The identifier index reads these files, whose comments and strings the lexer reads by the language's own rules, so a
word in a comment or string is never posted as a name:

- C and C++: `.c`, `.h`, `.cc`, `.cpp`, `.cxx`, `.hpp`, `.hh`;
- Java, Kotlin and Scala: `.java`, `.kt`, `.kts`, `.scala`;
- TypeScript and JavaScript: `.ts`, `.mts`, `.cts`, `.tsx`, `.js`, `.mjs`, `.cjs`, `.jsx`;
- shell: `.sh`, `.bash`, `.zsh`;
- CMake: `.cmake` and `CMakeLists.txt`.

Every other language is not read, and these are named in every answer about references:

- not extracted (Python): `.py`, whose strings and comments shell rules misread;
- not extracted (PowerShell): `.ps1`, the same;
- not extracted (Lua): `.lua`, whose comments and long strings no syntax reads;
- not extracted (Rust): `.rs`, whose raw strings and lifetimes C rules misread;
- not extracted (Go): `.go`, whose raw strings in backticks C rules end at the first line end;
- not extracted (C#): `.cs`, whose verbatim strings the same;
- not extracted (Zig): `.zig`, whose line strings the same;
- not extracted (Swift): `.swift`, whose raw strings (`#"..."#`) triple-quote rules read as code;
- not extracted (Dart): `.dart`, whose raw strings (`r'...'`) the same;
- not extracted (Groovy): `.groovy` and `.gradle`, whose slashy strings (`/.../`) the same;
- not extracted (MATLAB and Objective-C): `.m`, which the two share, so no one syntax reads it.

## Asking

1. Shapes, the named forms `tarn ask` reads words as, each selected by typing its name first (`files written`,
   `who-calls merge.yml`) and read from the words only on a cue that leaves no doubt (item 3):
   `files written`, `files read`, `who-writes <path|place>`, `who-calls <workflow>`, `who-calls <symbol>`,
   `uses <name>`, `pins <repo>`, `pinned-by <repo>`, `explains <repo|folder|file>`,
   `changed <repo|folder|file> [since <day|commit>]`, `reads-env [<variable>]`, `tasks <repo|org>` and
   `what-is <name>`.
   - `reads-env` answers a question that names a secret, token, key, credential or variable and a verb of passing,
     reading, using or needing, or that names a variable: in capitals, when some fact reads that very name, or, beside
     a secret noun, by the distinctive parts of its name (`cloudflare api token` names `CLOUDFLARE_API_TOKEN`; `token`
     or `key` alone names nothing). Each fact comes with the workflow or action the same job or step `uses:`,
     `<repo> passes <variable> to <uses>`.
   - `tasks` answers as `show` does when the words say queue, open, blocked, active or pending and name a repo or org:
     every open, active and blocked task of the queues that hold their tasks, a repo's own `TASKS.md`, else that of
     the repos beside it in its folder, else that of its org's docs tree, and every queue of an org named. Otherwise
     it lists the tasks naming the repo.
   - A shape's facts are in the answer only when the question names its subject as something the index holds:
     `who-writes` a target some fact writes, `pins` a repo or an object, `uses` and `who-calls` a name some code file
     posts and that the question writes as code (in backticks or quotes, or with an underscore, a digit or an inner
     capital), so `back` in prose names no symbol. A how or why question that names no exact subject (a variable, or a
     word holding a slash or a dot) runs no shape at all: its answer is a section.
   - A word that is an ordinary name (`host`, `library`, `core`, `tool` and the like, listed in `src/command_ask.c`)
     names a repo only when the question also gives the repo's key or org, or writes the name as code.
   - A name several repos share (a folder name such as `core`) names one of them only when the question gives its
     whole key or names the org of exactly one; otherwise the reading says the name is ambiguous and lists the
     candidates, and no shape answers for any of them.
   - `who-writes` is `files written` about one target, and names CMake as the one language it covers.
   - `pinned-by` lists every pin naming the repo by `<account>/<name>`, or, for a pin of a sibling folder, which names
     no account, by the folder's name, which any repo of that name would match and the answer says; a computed pin
     names no repo and is counted.
   - `explains` lists the sections whose links lead to the entity: its source doc, and each section holding a link to
     it, from its own repo's docs or from another repo's by its GitHub URL.
   - `changed` lists the newest commits (ten, or `--limit`) that changed the entity at the commit the scope reads it
     at, from git in its checkout, offline; `since` takes a day (`YYYY-MM-DD`) or a commit. `show` lists the last
     three changes of a repo, folder or file.
   - `spawns`, `listens` and `path` are not built: they need the C, TypeScript and shell extractors, which were measured
     not to pay (see the sink table).
2. `tarn query '<subject> <kind>[*] <object> [<column>=<value> ...]'`: `?` stands for anything, a `*` inside a name is
   a glob, any other text matches a name equal to it or ending in `/<text>`, `*` after the kind follows a chain of any
   length, and a filter matches one column. A malformed pattern is refused with exit 2 and the column at fault.
3. `tarn ask "<words>"` is an honest router (spisor rev 305). It finds the entities the words name and runs a shape
   only on an unmistakable cue: the shape's name typed first, a repo's whole key (`acme/engine`), or a name written
   as code (in backticks or quotes, an identifier's spelling, or a file or path with a dot or a slash). Words whose
   verbs fit a shape without such a cue (`which files are we writing to`, `who pins tool`) run no shape: they are
   answered from sections, since read as a shape they gave confident wrong facts. Its first line after the scope is
   how it read the question, `read as <shape>`, the words, the names, the cue (`by <cue>`, or `unrouted` when the
   verbs fit a shape that no cue named), and `instead <command>`, the exact shape a caller can type to ask the same
   thing typed, or `none` when no shape fits. It always adds the ranked sections. Every kind of doc is searched, and a record (the queue, decisions,
   handoff, FAQ, plans, specs and records) loses ties and nothing more: it ranks below a current doc whose score is
   within a quarter of its own, and above one it beats by more, which shares only incidental words with the question.
   A superseded record (its status line says so, `records.md` rule 6) loses the same margin to a record and ranks below
   the replacement its status line names; an archived file ranks below all. At most two sections of one doc are
   listed, each at its own heading, and each carries its tarn kind (`record` set in JSON for a record). A matching FAQ
   entry is never an answer: of each doc its links lead to, the section holding the question's rarest words is (each
   word it holds counting by its rarity over the whole index, and once more when its heading holds it), its score
   breaking a tie, and after it the best section whose heading holds a question word the first's heading does not,
   which answers another part of the question. A link in the entry's `Today` half is the measurement's provenance and
   is not followed. A question with no fact and no good section goes to the local gap log that
   `tarn gaps` lists.
4. A queue's tasks belong to the repo that holds the queue and to every repo their text names, so `show`, `map` and the
   `tasks` shape count them for both.
5. Every command takes `--json`, which is the contract a GUI or an agent reads, and `--all`, `--org`, `--repo` and
   `--branch development|default`; `ask` also takes `--limit <n>` and `--tests`.

## What never enters it

An inferred edge, prose turned into a fact, a file under a `vendor/` folder, a file whose format another project
defines (`repo.json`, `workspace.json`, `docs-config.yml`, `CONTENT.md`), and a secret: tarn holds none, and the
repos naula lists with the user's credentials are stored without them.
