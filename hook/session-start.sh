#!/bin/sh
# A SessionStart hook: prints what the nearest docs tree is missing, then brings the index of the working directory's
# repo up to date without a word. It never fails a session, so it always exits 0.

line_limit=20
index_limit_seconds=5
carriage_return=$(printf '\r')

is_docs_folder_of_a_repo() {
    [ "${1##*/}" = docs ] && [ ! -e "$1/.git" ] && [ -f "${1%/*}/docs/VERSION" ]
}

is_repo_tree() {
    [ -f "$1/docs/VERSION" ] && [ ! -e "$1/docs/.git" ]
}

follows_strictly() {
    [ -f "$1" ] || return 1
    IFS= read -r first_line < "$1" || [ -n "$first_line" ] || return 1
    first_line=${first_line%"$carriage_return"}
    number=${first_line#tarn }
    [ "$number" != "$first_line" ] || return 1
    case $number in
        '' | *[!0-9]*) return 1 ;;
    esac
    return 0
}

is_tree_root() {
    is_repo_tree "$1" && return 0
    is_docs_folder_of_a_repo "$1" && return 1
    follows_strictly "$1/VERSION"
}

find_tree_root() {
    directory=$PWD
    while [ -n "$directory" ] && [ "$directory" != / ]; do
        if is_tree_root "$directory"; then
            printf '%s\n' "$directory"
            return 0
        fi
        parent=${directory%/*}
        [ "$parent" = "$directory" ] && return 1
        directory=$parent
    done
    return 1
}

find_program() {
    if [ -n "$TARN_PROGRAM" ]; then
        [ -x "$TARN_PROGRAM" ] && printf '%s\n' "$TARN_PROGRAM"
        return
    fi
    command -v tarn 2>/dev/null
}

print_findings() {
    findings=$("$1" check --quick "$2" 2>&1 | grep -v ' snapshot-absent ')
    [ -z "$findings" ] && return
    printf '%s\n' "$findings" | head -n "$line_limit"
    total=$(printf '%s\n' "$findings" | wc -l | tr -d ' ')
    if [ "$total" -gt "$line_limit" ]; then
        printf 'tarn: %s more lines, run tarn check %s for all of them\n' "$((total - line_limit))" "$2"
    fi
}

# Exit 2 means no root is remembered or the folder is in no repo under it, which is no failure of the index; a run
# past the limit is stopped, and the next read command finishes it.
index_working_repo() {
    "$1" index --repo "$PWD" > /dev/null 2>&1 &
    index_process=$!
    deadline=$(($(date +%s) + index_limit_seconds))
    while kill -0 "$index_process" 2>/dev/null; do
        if [ "$(date +%s)" -ge "$deadline" ]; then
            kill "$index_process" 2>/dev/null
            break
        fi
        sleep 0.1
    done
    wait "$index_process" 2>/dev/null
    [ $? -eq 1 ] && printf 'tarn: tarn index --repo %s failed; run it to see why\n' "$PWD"
    return 0
}

program=$(find_program)
if tree_root=$(find_tree_root); then
    if [ -z "$program" ]; then
        echo "tarn: this tree follows the docs standard but tarn was not found; build it from intisy/tarn (cmake -S . -B build && cmake --build build) and put it on PATH or set TARN_PROGRAM"
        exit 0
    fi
    print_findings "$program" "$tree_root"
fi
[ -n "$program" ] && index_working_repo "$program"
exit 0
