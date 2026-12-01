# Source

The `source/` folder: the bottom of a repo's descent tree, a doc for each source folder whose why the code cannot say.

- **For:** explaining a source folder in the place a reader looking for that code would look, where the folder has a
  why: a constraint, a decision, a reason it is shaped as it is. `src/host/description/` has a doc at
  `source/src/host/description/README.md` when it needs one. A folder without a why gets no doc: `tarn show <folder>`
  generates its files, its facts and who references it from the index, so nothing is written that a program can read.
- **Reader:** someone who has found the right repo and topic and now needs the code.
- **Kind:** current. The child lists inside are generated (see `generated.md`); the prose is hand-written.
- **May appear:** once, as `docs/source/` of a repo docs tree. Never in an org docs tree.

## Rules

1. A source doc sits at the same relative path under `source/` as the folder it explains, as that folder's
   `README.md`; the path is the folder's path from the repo root. The root itself is `docs/source/README.md`, which is
   both `source/`'s folder README and the doc for the code files directly at the repo root. A doc folder exists only
   where its folder has a why, and every doc folder carries its `README.md`, so a folder whose why lives deeper keeps
   a short README of its own on the way down.
2. A `source/` folder naming a source folder that no longer exists, or holds no code, is refused as
   `source-doc-for-gone-folder`.
3. A folder holds code when it directly contains at least one file with a code extension, or when any folder under it
   does. Code extensions: `.c`, `.h`, `.cpp`, `.hpp`, `.ts`, `.js`, `.mjs`, `.java`, `.kt`, `.rs`, `.go`, `.py`,
   `.lua`, `.sh`, `.ps1`, `.cmake`, and files named `CMakeLists.txt`. Matching is case-sensitive as listed, and
   `CMakeLists.txt` is matched exactly.
4. The mirror ignores what is not the repo's own source: everything the repo's root `.gitignore` excludes (only that
   file counts), plus a fixed list in every repo: `build/`, `node_modules/`, `vendor/`, `siblings/` and `.git/`, at
   any depth, and the top-level `docs/` itself.
5. A source doc's `README.md` lists its children in a `source-children` block (see `generated.md`), each line
   `- [<name>](<path>) - <one line>`: the doc subfolders it has, in the folder form of `folder-readme.md`
   (`[<name>/](<name>/)`), and the code files directly in the source folder, linked by the relative path from the
   README to the file, with `<name>` equal to the file's base name exactly. A source subfolder without a doc folder, a
   non-code file and an ignored folder are not listed. This is the one exception to the child-line form.
6. A source doc is stale when its folder has commits newer than the doc's last commit by more than 14 days. That is a
   warning, never a refusal: `source-doc-stale` on the doc folder, with the day count and both dates. Each side counts
   only the files directly in its folder, since a subfolder has a doc of its own: the folder's code files (rule 3) and
   every file of its doc folder. A commit's time is its author date, since a rebase resets every committer date and
   would make a rebased doc look fresh. The checker asks the repo's git for the times, and skips:
   - a folder for which git is missing, fails, or knows no commit on either side (a file never committed);
   - a folder whose path, or the repo root's path, holds a character it cannot quote safely for the shell: `"`, `'`,
     `%`, `!` or a control character, and on Windows any non-ASCII character;
   - a folder whose path holds a character git would read as a pattern: `*`, `?` or `[`, and `\` outside Windows;
   - every folder in a shallow clone, whose one commit dates every file alike. The report then says so once, as
     `warned .:0 staleness-skipped`. A run that wants the check fetches the full history first.
   Under `--quick` the checker asks git nothing, so neither warning is given, and `name-gone` (see `category.md`) is
   skipped too; nothing else is.
