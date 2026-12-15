# TRAPS

`TRAPS.md`: the detail, incidents and environment facts behind the rules, read only on demand.

- **For:** holding what a rule's one line cannot: the incident that earned it, the environment fact it guards against,
  the grounds worth knowing once a rule's area comes up.
- **Reader:** a session working where a rule names it.
- **Kind:** current. Pruned like the rules: a fact that stops applying is deleted.
- **May appear:** once per org docs tree, in the records half. Never in a repo docs tree.

## Rules

1. `RULES.md` names it, by a Markdown link or a code span, with when to read it. A `TRAPS.md` that the tree's `RULES.md`
   never names is warned as `on-demand-unnamed`, because a file read only on demand is never read if nothing says when.
2. It holds no rule of its own. A rule lives in `RULES.md` (see `rules.md`); `TRAPS.md` carries only the detail behind
   one, so loading it is never needed to know what is required.
