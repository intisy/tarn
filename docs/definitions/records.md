# records

The `records/` folder, and the records half of an org docs tree as a whole.

- **For:** keeping what was done and measured: finished task reports and measurement runs.
- **Reader:** auditors.
- **Kind:** record.
- **May appear:** once per org docs tree, in the records half. A repo docs tree refuses it.

## Rules

1. The records half allows only the named files: `TASKS.md`, `DECISIONS.md`, `HANDOFF.md`, `FAQ.md`, `RULES.md`,
   `TRAPS.md` (see `traps.md`), `CLAUDE.md` (holding one `@` import of `RULES.md`), `plans/`, `specs/` and `records/`.
   This is the one place the list is written; `version.md` and the checker point here. Each is placed only there: below
   the root of an org docs tree, or anywhere in a repo docs tree, it is refused as `kind-not-allowed`. `RULES.md`,
   `TRAPS.md` and `CLAUDE.md` sit in the records half yet are current documents, pruned when a rule stops applying (see
   `rules.md`), and the index ranks them so; every other name here is a record.
2. A record is moved into `records/` byte for byte and never edited afterward, not for style, not for a renamed path.
   A move is checked by hash before and after.
3. The size budget (see `category.md`) does not apply to the records half.
4. For a public org the records half lives in a private repo beside the public descent tree; for a private org both
   halves share one repo. The private records repo is an org docs tree like any other (a root `VERSION`, see
   `version.md`), and its README lists its records as children, so it needs no kind of its own.
5. A public org docs tree holds no records. When the tree's own repo is public, by the repos snapshot or else by an
   anonymous `git ls-remote` of its primary remote answering (see `category.md`), every record at its root is refused
   as `record-in-public-tree`. When its visibility is unknown, records pass.
6. A record is never rewritten. Where a plan or a spec is superseded, one line under its title says so and names the
   replacement; that marker is the one permitted addition, and it never touches the body.
