#!/usr/bin/env bash
# The engine's numbers in one folder, the same way on every system: unit
# tests, --audit, --typos, --prefixes and --detect for German, English and
# Spanish. Meant for comparing two builds (before and after a change, or
# Windows and Linux): run it once per build, then diff the two summary.txt
# files. Timings and memory are taken out of summary.txt (they differ from
# run to run); the full outputs stay next to it.
#
#   scripts/engine_numbers.sh <prediction_tests executable> <output folder>
#
# Runs from the repository root (Git Bash on Windows, any shell on Linux),
# the measurements side by side; with PARALLEL=1 one after another, which
# makes the times in timings.txt worth comparing (a Release build). ONLY
# (an extended regular expression) keeps the measurements whose name it
# matches, e.g. ONLY='audit|middle-adjacent'.
#
# Inputs: the repository's word lists and samples; when present, also build/dict/added.txt (German words the list
# lacks) and build/downloads/es/holdout.txt (held-out Spanish sentences),
# which are not in the repository.
set -euo pipefail

if [ $# -ne 2 ]; then
    echo "usage: $0 <prediction_tests executable> <output folder>" >&2
    exit 2
fi
exe=$1
out=$2
cd "$(dirname "$0")/.."
mkdir -p "$out/runs" "$out/inputs"

# The most frequent words of each list, as measure_rules.ps1 takes them.
head -n 20000 resources/dictionaries/de_DE.txt > "$out/inputs/de_top20k.txt"
head -n 20000 resources/dictionaries/en_US.txt > "$out/inputs/en_top20k.txt"
head -n 20000 resources/dictionaries/es_ES.txt > "$out/inputs/es_top20k.txt"

added=build/dict/added.txt
holdout=build/downloads/es/holdout.txt

# One line per measurement: name, environment (or -), arguments.
jobs="$out/jobs.txt"
: > "$jobs"
job() { printf '%s\t%s\t%s\n' "$1" "$2" "$3" >> "$jobs"; }

job unit - ""
job de-audit-sample - "--audit de tests/audit/de_sample.txt"
job en-audit-sample - "--audit en tests/audit/en_sample.txt"
[ -f "$added" ] && job de-audit-added - "--audit de $added"
[ -f "$holdout" ] && job es-audit-holdout - "--audit es $holdout"
for language in de en; do
    for at in middle last first; do
        for kind in adjacent swap drop double; do
            [ "$at" = last ] && [ "$kind" != adjacent ] && continue
            job "$language-typos-$at-$kind" "PI_TYPO_AT=$at PI_TYPO_KIND=$kind" "--typos $language $out/inputs/${language}_top20k.txt"
        done
    done
    job "$language-prefixes-top" - "--prefixes $language $out/inputs/${language}_top20k.txt"
    job "$language-prefixes-sample" - "--prefixes $language tests/audit/${language}_sample.txt"
done
for kind in adjacent swap drop double accent; do
    job "es-typos-middle-$kind" "PI_TYPO_KIND=$kind" "--typos es $out/inputs/es_top20k.txt"
done
job es-prefixes-top - "--prefixes es $out/inputs/es_top20k.txt"
# Detection: each text against the other languages, two and three ticked.
job de-detect-en-2 "PI_DETECT_LANGUAGES=en,de" "--detect de tests/audit/de_sample.txt en"
job en-detect-de-2 "PI_DETECT_LANGUAGES=en,de" "--detect en tests/audit/en_sample.txt de"
job de-detect-en-3 "PI_DETECT_LANGUAGES=en,de,es" "--detect de tests/audit/de_sample.txt en"
job de-detect-es-3 "PI_DETECT_LANGUAGES=en,de,es" "--detect de tests/audit/de_sample.txt es"
job en-detect-de-3 "PI_DETECT_LANGUAGES=en,de,es" "--detect en tests/audit/en_sample.txt de"
job en-detect-es-3 "PI_DETECT_LANGUAGES=en,de,es" "--detect en tests/audit/en_sample.txt es"
if [ -f "$holdout" ]; then
    job es-detect-de-3 "PI_DETECT_LANGUAGES=en,de,es" "--detect es $holdout de"
    job es-detect-en-3 "PI_DETECT_LANGUAGES=en,de,es" "--detect es $holdout en"
fi

if [ -n "${ONLY:-}" ]; then
    grep -E "^[^	]*(${ONLY})" "$jobs" > "$jobs.only" || true
    mv "$jobs.only" "$jobs"
fi

run_one() {
    local name=$1 environment=$2 arguments=$3
    [ "$environment" = - ] && environment=""
    # shellcheck disable=SC2086
    env $environment "$exe" $arguments 2>&1 | tr -d '\r' > "$out/runs/$name.txt" || true
}
export -f run_one
export exe out
parallel=${PARALLEL:-$( (nproc || echo 4) 2>/dev/null )}
while IFS=$'\t' read -r name environment arguments; do
    printf '%s\0%s\0%s\0' "$name" "$environment" "$arguments"
done < "$jobs" | xargs -0 -n 3 -P "$parallel" bash -c 'run_one "$@"' _

# The summary: every output in a fixed order, timings and memory removed.
summary="$out/summary.txt"
: > "$summary"
while IFS=$'\t' read -r name environment arguments; do
    {
        echo "=== $name: $environment $arguments" | sed "s|$out/inputs/||"
        sed -E -e 's/\([0-9.]+ us per [a-z]+\)/(time)/' -e '/^word lists: loaded in /d' "$out/runs/$name.txt"
    } >> "$summary"
done < "$jobs"
# The times and memory alone, for comparing speed (see PARALLEL above).
timings="$out/timings.txt"
: > "$timings"
while IFS=$'\t' read -r name environment arguments; do
    grep -hoE '[0-9.]+ us per [a-z]+|word lists: loaded in .*' "$out/runs/$name.txt" | sed "s|^|$name: |" >> "$timings" || true
done < "$jobs"
echo "Saved: $summary, $timings"
