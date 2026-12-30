## What this is

A standard for documentation you descend like folders. A reader starts at an org's top, picks the one category that can
hold the answer, and goes deeper: each level is more detailed than the last, from the architecture at the top to a
mirror of the source tree at the bottom. Any question about a project can be answered by descending its docs, without
opening code until the last step.

The standard defines every kind of file a docs tree may hold, versions those definitions, and ships `tarn`, a
program whose `tarn check` command refuses a tree that breaks them and warns about drift no single push can show.

`tarn build` writes the reference of a repo's public C headers as Markdown, from the declarations and the comments in
them, and `tarn build --check` refuses a public declaration whose comment is missing or does not match it.

## What it is not

It is not a docs website or renderer: GitHub renders Markdown. It does not document code outside a repo or org that
adopts it, and it does not rewrite records such as plans, specs and decisions.

## Versions

Every docs tree declares the version it follows in one small file, and the checker judges it against that version, so a
tree is never misread by rules written for another version. Version 2 is the current one.

## Adopting

One command starts a repo or an org docs repo on the standard: `tarn adopt repo --standard-ref <commit>` prints
the files it would create, and `--write` creates them (the version file, README skeletons marked `to write`, and a
thin caller of tarn's docs workflow pinned to that commit). A file
that already exists is kept, so adopting twice changes nothing. `tarn adopt org` does the same for an org docs
repo and fills its list of repos from naula, which lists the org with your own git credentials; tarn itself
calls no provider's API and holds no credential.
