# Category

A category folder of a descent tree, the prose files in it, and the rules every descent file obeys: the size budget,
and the rules read from git and the index.

- **For:** one area of a project, with no overlap with another category, so a reader never has to guess which folder
  holds an answer.
- **Reader:** anyone descending from the architecture toward the code.
- **Kind:** current.
- **May appear:** in a descent tree only, at any depth below the root.

## Rules

1. A category is a folder holding a `README.md` (see `folder-readme.md`), prose `.md` files and subfolders, under any
   name. Nothing else is allowed in it: no code, no plans, no tasks, no generated output except marked generated blocks
   (see `generated.md`).
2. Two categories never cover the same question. At an org, a category links down into a repo's own docs, and a repo's
   docs links down toward its source.
3. A prose file is one topic. It goes deeper than the README above it and never repeats it.
4. Links inside one tree may go in any direction. A link that leaves the tree goes downward only: an org's docs to a
   repo's docs, a repo's deepest docs to its source files. It crosses into another repo or org only where the target
   has a version file (see `version.md`); the checker refuses a link into a repo the repos snapshot marks `not` as
   `link-into-nonstandard`.
5. A link must resolve. A public tree never links to, or names, a private repo or path; the checker refuses a repo the
   repos snapshot marks `private`, named in a repo it marks `public`, as `public-names-private`.
6. A path in a living doc follows a move in the same commit; a path in a record keeps the form it had.
7. A docs tree holds no code, build output or secrets, and nothing a generator can recompute outside a marked generated
   block. A one-off prompt or a folder that no longer exists is deleted, not kept.

## The repos snapshot

Rules 4 and 5, and the `org-repos` block of `generated.md`, depend on facts outside the tree: which repos are
private, which follow the standard, and what each is for. tarn never calls a provider's API to learn them (spisor rev
305). The org's repos come from naula: `tarn check` runs `naula repos <org> --json`, an optional external program
found as git is, which lists each account of the org with the user's own git credentials; the org is the folder a
root holds the checked repo under, else the account of its primary remote. A listed repo whose checkout the root
holds gives its version file and purpose sentence; one not on disk counts as `not` and has no purpose, since tarn
reads no host's files. `--snapshot <file> --repository <owner>/<name>` gives the same facts as a file instead, the
second naming the repo being checked. Without either, or with `--quick`, which runs no program, the rules that need
the org's repos are skipped and the report says why in one line, `warned .:0 org-unlisted`; naula listing an
account with no credential is warned `org-listed-anonymously`, since its private repos are missing. Where the checks
that need private access run is wherever someone runs `tarn check` with naula and their own access; the docs workflow
holds no credential and runs the anonymous checks alone.

Whether a linked repo exists and is public needs no listing: an anonymous `git ls-remote` of its URL answers it on
any host, with no secret. git is run as tarn runs every program, from absolute `PATH` entries, from a folder inside
no repo, with every credential helper, askpass program and extra header switched off, `GIT_TERMINAL_PROMPT=0`, and
20 seconds to answer. The checked repo is public when its own primary remote answers, unless the listing says
otherwise.

1. The snapshot is a text file of one line per repo, `<owner>/<name> <public|private> <follows|not|archived>`, then
   ` - <purpose>` when the repo's purpose sentence is known (see `folder-readme.md` rule 10), and nothing else: no
   JSON, no comments, no blank lines, words separated by exactly one space (no tab, no trailing space, and a purpose
   neither empty nor padded). A byte order mark and CRLF line endings are tolerated. `<owner>` and `<name>` hold letters, digits, `.`, `_`
   and `-`. `follows` means the repo has a version file of either kind (see `version.md`). `archived` means the repo is
   archived on the provider, whatever else is true of it: it exists, with the visibility stated, for every rule below,
   and it counts as not following, since an archived repo is never migrated.
   It is the one state that is left out of the `org-repos` map and its warnings (see `generated.md`).
2. Bad usage, exit 2: a snapshot that cannot be read, a line in another form, a repo listed twice (ignoring case), a
   `--snapshot` without `--repository` or the reverse, and a `--repository` the snapshot does not list. The visibility
   of the repo being checked is read from its own line.
3. A doc names a repo when two adjacent segments of a slash-separated word in its text spell `<owner>/<name>`. So
   `<owner>/<name>` alone names it, and so does a path into or through it (`<owner>/<name>/plans/x.md`,
   `GitHub/<owner>/<name>`) and any address of it (`https://github.com/<owner>/<name>?tab=readme`), clone URLs
   included: a `.git` ending the name is not part of it, and `:` separates words, so
   `https://github.com/<owner>/<name>.git` and `git@github.com:<owner>/<name>.git` name it. Each segment is
   whole: `<owner>/<name>-more` and `my-<owner>/<name>` name nothing, and a sentence's closing full stop is not part
   of the word. Names are compared ignoring case, as GitHub does. Fenced code blocks and inline code are read too,
   since a name in code is published all the same; only the link rules skip code.
4. In a repo the snapshot marks `public`, naming a repo it marks `private` is refused as `public-names-private`, once
   per repo per line. A private repo may name any repo. In a public repo, a link into
   `https://github.com/<owner>/<name>` that the snapshot does not list is asked of its host with the anonymous
   `git ls-remote` above: one that does not answer is refused as `public-names-private` (private or gone), and one that
   gives no answer either way is warned `link-unchecked`, once per repo.
5. A link whose target is `https://github.com/<owner>/<name>` (or `http://`, with or without `www.`, in any case),
   with anything after it, a clone URL's `.git` ending the name included, into a repo the snapshot marks `not` is
   refused as `link-into-nonstandard`. A link into a repo marked `follows`, into the repo being checked, and into
   anything the snapshot does not list (an outside site) passes, and so do the lines of an `org-repos` block (see
   `generated.md`), whose job is to list the repos that do not follow yet. Links inside fenced or inline code are not
   links and are skipped.
   A known limit: the snapshot lists the repos of the checked repo's org only, so a link into a repo of another org
   passes whether or not that repo follows, since an anonymous probe tells existence and nothing more.
6. The rules read every file the descent walk reads: each README and prose file of the tree.
7. Without the org's repos, rule 4 on names and rule 5 are skipped, an `org-repos` block is left as it is, and the
   report says so in one line, `warned .:0 org-unlisted`; the link probe of rule 4 still runs.

## Size budget

A descent-tree file over 400 lines is a warning. A file that grows past it should become a folder with its own
`README.md`, since a doc that grows too large usually means the thing it explains is badly structured. A justified
exception is recorded by a first line of the file that reads `<!-- size: <reason> -->`, which silences the warning for
that file. The budget does not apply to records (see `records.md`).

## Rules read from git and the index

These read more than one file at a time: the repo's history, through git, and every section of the tree. `tarn check`
builds its own index of the repo it checks, alone, in a new folder under the system's temporary folder that only its
owner may enter, and deletes it afterwards, removing first any such folder a check left when its process died; it
never opens the index of the cache place, so a check never depends on a developer's machine.

1. `name-gone`: a name a descent doc carries in inline code, a path (`src/a.c`, `docs/`, `merge.yml`) or an
   identifier (`tarn_store_open`, `tarn_store_open()`), that the repo held at the commit `git blame` gives for the line
   and no longer holds at the commit being checked. A path is held when the commit's tree has it as a file or folder,
   or as the end of one after a `/`; an identifier when the identifier index posts it from a code file at that commit,
   so a word in a comment or a string is no identifier, and a file under `vendor/` posts nothing. An identifier the
   index no longer posts is still held while any tracked file outside the docs tree holds it as a whole word at the
   commit being checked, since the index reads code only and a name lives on in data, definition and build files too
   (a fact kind in `kinds.def`); an org tree, whose docs tree is the whole repo, has no such file. A name the repo held
   and no longer holds is refused: no fact says which repo declares a name, so any file posting it counts. A name the
   repo never held is an ordinary word in backticks, or another repo's name, and passes, and so does a line not
   committed yet, a line inside a generated block (whose names another repo owns) and fenced code. A link needs no such rule:
   a link to a gone file is already refused as `dead-link`. The rule asks git, so a tree that is not a checkout is not
   checked and `--quick` skips it. A shallow clone, whose one commit dates every line alike, and a check that cannot
   make its own index (no temporary folder, or one it cannot write) are skipped with one warning,
   `warned .:0 name-gone-skipped`, saying why.
2. `section-duplicated` (warning): two sections of the tree's README and prose files, outside fenced code and
   generated blocks, whose text overlaps: counted as runs of five words, the later section, by path and line, is
   warned once when it shares 40% of the shorter section's runs with an earlier one, naming it. A section of fewer
   than 20 runs, about 24 words, is too short to count. Both numbers were measured on weivel's trees on 2026-12-01:
   at 40% every pair warned there was one description written twice, and template sentences of one-line READMEs shared
   their runs below 20.
