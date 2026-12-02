#!/bin/sh
# usage: tests/proof/run.sh <tarn executable> <output folder>
# The proof grades tarn's output verbatim, never a composed answer (intisy/docs tarn two spec section 13). It indexes
# the root first, fetched, with the proof's own records and version 1's proof records left out: they quote every
# question verbatim, and a search that finds the question it was asked proves nothing.
set -u
tarn=$1
out=$2
checkout=$(cd "$(dirname "$0")/../.." && pwd)
mkdir -p "$out/outputs"

save() {
    name=$1
    shift
    "$tarn" "$@" > "$out/outputs/$name.txt" 2>&1
    echo "$?" > "$out/outputs/$name.exit"
    "$tarn" "$@" --json > "$out/outputs/$name.json" 2>&1
    echo "$?" >> "$out/outputs/$name.exit"
    printf '%s\t%s\n' "$name" "tarn $*" >> "$out/commands.tsv"
}

# Each repo's commit as the store reads it, from show's JSON: taken before the questions, so every answer reads these
# commits, and again after them, so a ref that moved during the run is named rather than hidden.
commits() {
    "$tarn" map --all --json | grep '"kind": "repo"' | grep -v '"not_on_disk"' |
        sed 's/.*"key": "\([^"]*\)".*/\1/' | sort -u | while read -r key; do
        commit=$("$tarn" show "$key" --json 2>/dev/null | grep -o '"commit": "[0-9a-f]*"' | head -n 1 |
            sed 's/.*"\([0-9a-f]*\)"$/\1/')
        printf '%s\t%s\n' "$key" "${commit:-none}"
    done
}

"$tarn" index --fetch --exclude '*/records/*tarn-two-proof*' --exclude '*/plans/*tarn-two-holdout*' \
    --exclude '*/records/*the-proof*' \
    > "$out/index.log" 2>&1
echo "index exit: $?" >> "$out/index.log"
: > "$out/commands.tsv"
commits > "$out/repos.tsv"
{
    echo "tarn commit: $(git -C "$checkout" rev-parse HEAD)"
    echo "tarn tree dirty: $(git -C "$checkout" status --porcelain -- src cmake CMakeLists.txt vendor | wc -l) files"
    echo "run at: $(date -u +%Y-%m-%dT%H:%M:%SZ)"
} > "$out/run.txt"

# Each line: id, class, the scope ask runs in, the typed shape (- where none fits), the question's words; tab separated.
questions=$(cat <<'EOF'
four-1	structural	--all	query|? calls-workflow *merge.yml|--all	which repos still call merge.yml
four-2	structural	--all	query|? pins *core*|--all	what pins weivel core in an install
four-3	structural	--all	query|? references runtime_processes_*|--all	who consumes the processes definition
four-4	how-or-why	--all	show|naula	how does naula use its own system
files-written	files-written	--org spisor	query|? writes-file ?|--org spisor	which files are we writing to
weivel-01	how-or-why	--all	-	How does a plugin reach a C library, in TypeScript, down to the call?
weivel-02	how-or-why	--all	-	What does the core decide, and why does it never call back into a language?
weivel-03	how-or-why	--all	-	How does a Java host load the core's binary, on Java 8 and on Java 22?
weivel-04	how-or-why	--all	-	A plugin stops while another waits on its service: what happens to the waiter and to what it was granted?
weivel-05	how-or-why	--all	-	How does a manifest get from a JSON file on disk into the core, and can a host skip that step?
weivel-06	how-or-why	--all	-	Where does activation order come from, and what does a cycle do?
weivel-07	how-or-why	--all	-	The core reads no clock: how do timeouts work, and who drains the event queue?
weivel-08	how-or-why	--all	-	What is a description, and how does a language that cannot read a C header bind a library with it?
weivel-09	how-or-why	--all	-	Which operations may block, and how does TypeScript keep them off its main thread?
weivel-10	how-or-why	--all	-	How do I know the Java and TypeScript implementations behave the same; what is a vector and who runs it?
weivel-11	how-or-why	--all	-	How do two processes talk today, plugin to plugin and host to host?
weivel-12	how-or-why	--all	-	Where does the core's binary come from, and how is it checked?
weivel-13	how-or-why	--all	-	What does a new language implementation need, module by module?
weivel-14	how-or-why	--all	-	What will weivel never assume about the project using it?
weivel-15	how-or-why	--all	-	How does a plugin read its config and a secret, and who provides them?
holdout-11	structural	--all	query|? reads-env CLOUDFLARE_*|--all	Which repos need a Cloudflare API token in CI, and do they all deploy through the shared workflow?
holdout-12	structural	--all	show|store/kendo/docs	What is open in kendo?
holdout-13	how-or-why	--all	-	Why don't we split TASKS.md into an open file and a done file? It's mostly closed tasks.
holdout-14	how-or-why	--all	-	Why does a repair step that runs at startup have to exit zero even when the repair fails?
holdout-15	how-or-why	--all	-	If my laptop is on a cafe wifi, can the other storage nodes still reach its sync ports?
holdout-16	how-or-why	--all	-	Why can't a scad model repo be built on its own, and how do the models stay on the same lib version?
holdout-17	how-or-why	--all	-	If we turn on PDC block storage and then go back to an older Slimefun jar, do we lose blocks?
holdout-18	how-or-why	--all	-	Why is the public pinaxis dashboard a month behind, and why do small categories disappear from it?
holdout-19	how-or-why	--all	-	Why does daukle never write what a resolver finds into my daukle.toml?
holdout-20	how-or-why	--all	-	Can I rename the GitHub folder on this machine without breaking things, and what has to be fixed after?
EOF
)

tab=$(printf '\t')
echo "$questions" | while IFS=$tab read -r id class scope shape words; do
    if [ "$shape" != "-" ]; then
        command=${shape%%|*}
        rest=${shape#*|}
        argument=${rest%%|*}
        if [ "$rest" = "$argument" ]; then
            save "$id.shape" "$command" "$argument"
        else
            # shellcheck disable=SC2086
            save "$id.shape" "$command" "$argument" ${rest#*|}
        fi
    fi
    # shellcheck disable=SC2086
    save "$id.ask" ask "$words" $scope
done

save map map --all
save gaps gaps --all
commits > "$out/repos-after.tsv"
if ! cmp -s "$out/repos.tsv" "$out/repos-after.tsv"; then
    echo "refs moved during the run, so answers before and after the move read different commits:" >> "$out/run.txt"
    diff "$out/repos.tsv" "$out/repos-after.tsv" >> "$out/run.txt"
fi
