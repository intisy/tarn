# Version

The file that declares which version of the standard a docs tree follows, and how a tree moves from one version to the
next.

- **For:** letting the checker refuse a tree written for another version instead of misreading it, and telling a
  reader which version a tree follows.
- **Reader:** the checker, and anyone asking which version a tree follows.
- **Kind:** current.
- **May appear:** as `docs/VERSION` in a repo docs tree, or as `VERSION` at the root of an org docs tree. Never both in
  one tree.

## Rules

1. The file is exactly one line, `tarn <n>`, where `<n>` is a whole number, and nothing else. Version 2 reads
   `tarn 2`. A CRLF line ending and a missing final newline are tolerated.
2. A repo with `docs/VERSION` is a repo docs tree rooted at `docs/`: descent kinds only, records refused.
3. A repo with a root `VERSION` reading `tarn <n>` is an org docs tree rooted at the repo root: descent kinds plus the
   records half that `records.md` rule 1 names. A public org splits this across two repos: the public one carries the
   descent tree and holds no records (checked with a snapshot marking it `public`, each is refused as
   `record-in-public-tree`), and a private records repo, itself an org docs tree with a root `VERSION`, carries the
   records and lists them in its README (see `records.md` rules 4 and 5).
4. At the root of an org tree the checker ignores every entry whose name starts with `.` (`.github/`, `.gitignore`,
   `.gitattributes`), `LICENSE`, and `VERSION`. In a repo tree it reads `docs/` only. A repo's root `CONTENT.md` is the
   input of a README generator, a format another project defines, so tarn neither defines nor reads it. The root
   `README.md` of an org tree is a descent README, not a generated one.
5. A `VERSION` file is not a child for `folder-readme.md`: a README need not list it.
6. The checker reads one version. A tree declaring an older one is refused as `version-old` on line 1 of the version
   file, naming the upgrade below, and a newer one as `version-unknown`. A tree that cannot move yet keeps checking
   against the last tarn commit of its version: its caller pins that commit as `standard-ref`, which is temporary and
   names the task that moves the tree.
7. Another repo or org counts as following the standard when its tree has a version file of either kind whose first
   line is exactly `tarn <n>`. The repos snapshot marks such a repo `follows` (see `category.md`), and the session
   hook reads a root `VERSION` the same way.
8. Each version ships a change list that says exactly what to change, and an automatic upgrade where the change is
   mechanical. Version 2's is the upgrade below; its changes are a source doc only where a folder has a why
   (`source.md`), a tree's purpose written once, as the first sentence of its top README (`folder-readme.md`), the
   `org-repos` block rendering those sentences and keeping no text of its own (`generated.md`), the rules read from git
   and the index (`category.md`), and `CONTENT.md` no longer read.

## Adopting

`tarn adopt repo --standard-ref <commit> [--write] [<repo root>]` and
`tarn adopt org --standard-ref <commit> --snapshot <file> --repository <owner>/<name> [--write] [<repo root>]`
start a tree in one step. `<commit>` is the full 40-character `intisy/tarn` commit the workflow caller pins, since
everything is pinned by commit while publishing is halted. `org` fills its `org-repos` block from the repos snapshot,
so it requires `--snapshot` and `--repository`; `repo` refuses them, since nothing it writes reads them. A first
argument `adopt` always means this command, so a repo root of that name is checked as `./adopt`.

1. `adopt repo` plans `docs/VERSION` (`tarn 2`), `docs/README.md`, a `README.md` for every descent folder already
   under `docs/` (depth first, by byte order), a `README.md` with its `source-children` block filled for every folder
   of a source mirror that already exists under `docs/source/` (it starts no mirror of its own, since a source doc is
   written only where a folder has a why, see `source.md`), and `.github/workflows/docs.yml`. `adopt org` plans the
   root `VERSION`, the root `README.md` with its `org-repos` block filled, a `README.md` for every descent folder
   already under the root (records and entries starting with `.` are not descent folders), and the same caller.
2. A planned README is a skeleton: the paragraph and every hand-written child text read `to write` (see
   `folder-readme.md` rule 9). Its child lines list every child the folder already has, so an adopted tree is refused
   only for what a kept file leaves wrong.
3. The caller is the thin caller of `intisy/tarn/.github/workflows/check-docs.yml` at `<commit>`: `mode: check` on
   push and pull request, `mode: warn` on a weekly schedule and on a manual run, with `standard-ref` the same commit.
   Warn mode runs `tarn check --warn-only`, which prints every finding, refused and warned, and exits 0, so the issue
   it keeps carries a refusal that an outside change caused (a repo turned private, a target that stopped
   following), which no push to this repo would show. The caller grants `contents: read` at the top and
   `issues: write` on the warn job alone, the one job that keeps that issue.
   Both jobs pass the repo's `TARN_TOKEN` secret as `envPAT`, the token `check-docs.yml` lists the owner's private
   repos with; without it the job token sees public repos only, so a private repo would be missing from its own
   snapshot. It never passes `secrets: inherit`, which would hand every secret to the called workflow.
4. It prints one line per planned file, in the order above: `create <path>` for a file it writes, `keep <path>` for
   one that exists already under any case, which it never opens for writing. `adopt org` then prints
   `does-not-follow <owner>/<name>` for each repo its `org-repos` block marks as not following, sorted by name.
5. Without `--write` nothing is written. With it, the `create` files are written, so adopting twice changes nothing:
   the second plan lists only `keep` lines.
6. It exits 0 when the plan is carried out and 2 on bad usage. It exits 1, naming the path, when the repo already
   declares the other kind of tree (a `docs/VERSION` for `org`, a root `VERSION` reading `tarn <n>` for `repo`), when
   the version file it would write exists and does not read `tarn <n>` (a project's own `VERSION` reading `1.2.3`, for
   `org`), when a folder it would write into exists only under another case (`Docs/` where it plans `docs/`), when
   `adopt org` is given a repo the snapshot marks `public` whose root holds a record (see `records.md`), since a public
   org tree holds none, and when a file cannot be written. The record's refusal is a plain message, `<path> is a
   record, and a public org docs tree holds none`, without the checker's code `record-in-public-tree`. In the first
   four cases it prints no plan and writes nothing; on a failed write it has printed the plan, and the files after the
   one that failed are not written.
7. An adopted tree with nothing kept passes `tarn check` with only warnings: `prose-to-write` for each placeholder,
   `purpose-missing` until the top README's first sentence is written, and `snapshot-absent` when it is checked
   without a snapshot.

## Upgrading

`tarn upgrade --standard-ref <commit> [--write] [--snapshot <file> --repository <owner>/<name>] [<repo root>]` moves
a tree from version 1 to version 2. An org tree requires `--snapshot` and `--repository`, since its `org-repos` block
renders each repo's purpose from the snapshot, and a repo tree refuses them.

1. It plans, in this order, one line per change: `version <path> tarn 2` for the version file; `pin <workflow>
   <commit>` for each file under `.github/workflows` that calls `intisy/tarn/.github/workflows/check-docs.yml`, whose
   commit after `@` and whose `standard-ref:` commit become `<commit>`; `remove <path>` for each source README that
   holds only a skeleton or only child lines (nothing but blank lines, headings, `to write`, generated markers, child
   lines and a size exception) and has no kept doc below it, with its folder, the line saying how many hand-written
   child texts the removal drops; `edit docs/README.md` when the whole source mirror
   goes, which drops the child line naming `source/`; and `regenerate <path>` for each file whose generated blocks
   change, among them an `org-repos` block whose texts were kept by hand. It prints `nothing to change` when the tree
   has moved already.
2. Without `--write` nothing is written. With it the plan is applied in its order, keeping each file's line endings,
   so upgrading twice changes nothing: the second run prints `nothing to change`.
3. It exits 0 when the plan is carried out and 2 on bad usage. It exits 1 when the repo has no version file of either
   kind, when its version file declares a version newer than this tarn knows, and, naming the path, when a file
   cannot be written.
4. An upgraded tree passes `tarn check` wherever its version 1 tree passed, but for what version 2 adds: a missing
   purpose sentence and the warnings of the rules read from git and the index.
