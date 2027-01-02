#!/usr/bin/env bash
# gate_selftest.sh — behaviour tests for gate.sh's write-directory and named-
# resource (claim) locks and for gate_tier.sh's batch assembly.
#
# Two modes:
#   (no arguments)            driver: run the cases below, print one line per
#                             case, then one verdict line; exit with the
#                             number of failed cases.
#   --stub <label> <events> <go> [ignored...]
#                             the payload of a gate leg: append
#                             "start <label>" to <events>, wait until <go>
#                             appears, remove that file, then append
#                             "finish <label>". Every argument after <go> is
#                             ignored on purpose — the driver puts the
#                             directory flags there so the script under test
#                             derives the lock from the same spelling the
#                             real flags are written in, and the stub has no
#                             business parsing them.
#
# The gate script under test is <repo>/tools/gate.sh, and the batch assembler
# case A10 drives is <repo>/tools/gate_tier.sh. NLANG_GATE_SH and
# NLANG_GATE_TIER_SH override those paths: the mutation checks point gate.sh at a
# modified copy under temp/, which is the only way to test a broken gate.sh
# without editing the repository copy (the repository copy must not be edited at
# all while some other gate batch is running). A10 needs no override — it drives
# the repository copy and only redirects where that script writes its logs.
#
# All driver artifacts live in one private workspace: the test trees, the
# event files, the GO files, each leg's <stem>.console, and a private
# NLANG_GATE_LOCK_DIR so a selftest never queues behind a real gate batch.
# Assertions compare event order and log lines only — no timing assumptions,
# so a busy machine cannot turn a correct implementation red (spec D-10).

set -u

# One global budget, spent once. Per-case timeouts would let the cases sum to
# many minutes and hit the ctest TIMEOUT for this entry before the sentinel
# could print who holds the lock — the one clue the sentinel exists to print.
# 200s gives the measured ~110s floor (the four deliberate-wait cases add a
# fixed 46s of timeout windows) a ~1.8x margin on a slower machine; a hung
# case is cut by its own timeout window, so the sentinel only bounds how
# long later cases can still start, never how long a hung one runs.
SELFTEST_SENTINEL_S=200

REPO=$(cd "$(dirname "$0")/.." && pwd)
GATE_SH=${NLANG_GATE_SH:-$REPO/tools/gate.sh}
TIER_SH=${NLANG_GATE_TIER_SH:-$REPO/tools/gate_tier.sh}
#The stub doors' interpreter resolves through the tier's own resolver
#(gate_python.sh): a hardcoded pin broke a10/a20 on machines whose
#conda lives in the per-user default directory.
. "$REPO/tools/gate_python.sh"
SELF="$REPO/tools/gate_selftest.sh"

# --- stub mode --------------------------------------------------------------

if [ "${1:-}" = "--stub" ]; then
    if [ "$#" -lt 4 ]; then
        echo "usage: $SELF --stub <label> <events-file> <go-file> [ignored...]" >&2
        exit 64
    fi
    label="$2"; events="$3"; go="$4"
    printf 'start %s\n' "$label" >> "$events"
    # GO means "this leg may finish now". Removing it before recording the
    # finish is what keeps a leftover GO from releasing the next round's leg.
    while [ ! -e "$go" ]; do
        sleep "${NLANG_GATE_POLL_S:-1}"
    done
    rm -f "$go"
    printf 'finish %s\n' "$label" >> "$events"
    exit 0
fi

# --- driver mode ------------------------------------------------------------

WS=$(mktemp -d)
cd "$WS" || exit 1
# pwd, not $WS as mktemp printed it: with TMPDIR set to a Windows spelling
# (measured: TMPDIR=F:/temp/AppData) mktemp prints that spelling back, while
# pwd always gives the POSIX form. The relative spellings in the cases and the
# MSYS path rules both want the POSIX form.
WS=$(pwd)
export NLANG_GATE_LOCK_DIR="$WS/lock"
export NLANG_GATE_POLL_S=1
# A stray exported value would make the "no write directory derived" case
# measure the caller's environment instead of the command line; the cases
# that want it set it per command (spec D-3 forbids exporting it).
unset NLANG_GATE_WRITE_DIR

sentinel_deadline=$(( $(date +%s) + SELFTEST_SENTINEL_S ))

deadline() { # seconds left in the global budget, never negative
    left=$(( sentinel_deadline - $(date +%s) ))
    [ "$left" -gt 0 ] && echo "$left" || echo 0
}

pending_gos=()   # GO files still to hand out, released on the way out

# The key-to-directory mapping A3 builds in its mapping window, kept for A4,
# whose argv has to be written before its own legs hold the locks. One key and
# one path per line, in the same order (the lock key is the claim directory's
# name, spec D-8). Empty until A3 has seen both claims.
a3_keys=""
a3_paths=""

# release_all_legs: hand out every GO still owed, and forget about them.
release_all_legs() {
    local go
    for go in ${pending_gos[@]+"${pending_gos[@]}"}; do
        [ -e "$go" ] || touch "$go"
    done
    pending_gos=()
}

cleanup() {
    # A leg whose case failed is still waiting for its GO; hand it out, then
    # wait, so no stub process outlives the workspace it writes into.
    release_all_legs
    wait
    rm -rf "$WS"
}
trap cleanup EXIT

failures=0

pass() { printf 'selftest: PASS %s\n' "$1"; }

# A failed case leaves its legs parked on their GOs, and a parked leg keeps the
# write-directory lock it claimed. The next case then counts that lock among its
# own holders and fails for a reason that belongs to the previous case, so a
# single defect would burn the whole budget. Draining the legs here keeps a red
# run to exactly the case that is red.
fail() {
    printf 'selftest: FAIL %s: %s\n' "$1" "$2"
    failures=$(( failures + 1 ))
    release_all_legs
    wait
}

skip() { printf 'selftest: SKIP %s: %s\n' "$1" "$2"; }

# await <file> <fixed-string>: poll until the string shows up in the file,
# using the remaining global budget as the only deadline.
await() {
    local file="$1" want="$2"
    while [ "$(deadline)" -gt 0 ]; do
        if [ -f "$file" ] && grep -F -q -e "$want" -- "$file"; then
            return 0
        fi
        sleep "$NLANG_GATE_POLL_S"
    done
    return 1
}

# count_lines <file> <fixed-string>: how many lines contain the string
# (0 when the file was never written).
count_lines() {
    if [ -f "$1" ]; then
        grep -F -c -e "$2" -- "$1"
    else
        echo 0
    fi
}

# go_file <case> <label>: the one-shot release signal for one leg of one case.
# Keyed by case name as well as label so a GO left over from an earlier case
# cannot release a later leg.
go_file() { printf '%s/%s-%s.go\n' "$WS" "$1" "$2"; }

# leg <name> <stem> <go-or-empty> <command...>: start one gate leg in the
# background. gate.sh writes the command's own output to <stem>.out/.err; the
# leg console holds what gate.sh itself prints (its LOCK and GATE lines), all
# of which it writes to stdout, so redirecting both streams here loses nothing.
leg() {
    local name="$1" stem="$2" go="$3"
    shift 3
    if [ -n "$go" ]; then
        pending_gos+=("$go")
    fi
    bash "$GATE_SH" "$name" "$stem" "$@" > "$stem.console" 2>&1 &
}

# release_leg <go>: let one waiting leg run to its finish.
release_leg() {
    local go="$1"
    if [ -e "$go" ]; then
        return 0
    fi
    touch "$go"
}

# leg_env <name> <stem> <go> <dir> <command...>: as leg, but the write directory
# reaches gate.sh through the environment instead of argv. The assignment has to
# sit on the same line as the command — exporting it would re-point every later
# gate on the machine (spec D-3) — which is why this cannot go through leg().
leg_env() {
    local name="$1" stem="$2" go="$3" dir="$4"
    shift 4
    if [ -n "$go" ]; then
        pending_gos+=("$go")
    fi
    NLANG_GATE_WRITE_DIR="$dir" bash "$GATE_SH" "$name" "$stem" "$@" > "$stem.console" 2>&1 &
}

# leg_claim <name> <stem> <go> <resource> <command...>: as leg, but the leg
# also declares one named resource (gate timing D-11). The option has to
# precede the leg name on gate.sh's command line (a --claim after the name
# belongs to the wrapped command, not to the lock), which is why this is a
# third launch helper rather than extra arguments to leg().
leg_claim() {
    local name="$1" stem="$2" go="$3" resource="$4"
    shift 4
    if [ -n "$go" ]; then
        pending_gos+=("$go")
    fi
    bash "$GATE_SH" --claim "$resource" "$name" "$stem" "$@" > "$stem.console" 2>&1 &
}

# claim_holder_records <count> / claim_holder_dump: the claim-root mirrors of
# holder_records and holder_dump (the pairing is resource-name to holder
# through the flag directory's own name, so no second copy of the mapping
# lives here — spec 八.2).
claim_holder_records() {
    local want="$1" n files f key name
    while :; do
        files=$(find "$WS/lock/claim" -mindepth 2 -maxdepth 2 -name holder.info -print 2>/dev/null)
        n=$(printf '%s\n' "$files" | grep -c .)
        [ "$n" -eq "$want" ] && break
        [ "$(deadline)" -gt 0 ] || return 1
        sleep "$NLANG_GATE_POLL_S"
    done
    while IFS= read -r f; do
        [ -n "$f" ] || continue
        key=$(basename "$(dirname "$f")")
        name=$(sed -n 's/^name=//p' "$f" | head -1)
        printf '%s\t%s\n' "$key" "$name"
    done <<< "$files"
}

claim_holder_dump() {
    local f
    while IFS= read -r f; do
        [ -n "$f" ] && printf '%s {%s}\n' "$f" "$(tr '\n' ' ' < "$f")"
    done < <(find "$WS/lock/claim" -mindepth 2 -maxdepth 2 -name holder.info -print 2>/dev/null)
}

# holder_records <count>: poll until exactly <count> write-directory holder
# files exist, then print one line per holder as <key>, <name>, <path>,
# tab-separated. The driver reads the key-to-directory pairing out of the
# holder files rather than re-running the normalization recipe itself: a second
# copy of that recipe in the test would turn red twice over whenever the
# implementation changes, and a green run would then prove nothing about the
# pairing (spec 八.2). The key half is what a later case needs to order its own
# argv, and the name= half says which leg made which claim, which is the only
# way to tell a claim on the right directory from a claim on some other one.
# find instead of a glob, because an unmatched glob stays literal and prints
# its own no-such-file line into the result.
holder_records() {
    local want="$1" n files f key name path
    while :; do
        files=$(find "$WS/lock/wdir" -mindepth 2 -maxdepth 2 -name holder.info -print 2>/dev/null)
        n=$(printf '%s\n' "$files" | grep -c .)
        [ "$n" -eq "$want" ] && break
        [ "$(deadline)" -gt 0 ] || return 1
        sleep "$NLANG_GATE_POLL_S"
    done
    while IFS= read -r f; do
        [ -n "$f" ] || continue
        # The directory the lock was claimed under is named by the key (spec
        # D-8), so the parent directory's name is the key itself.
        key=$(basename "$(dirname "$f")")
        name=$(sed -n 's/^name=//p' "$f" | head -1)
        path=$(sed -n 's/^path=//p' "$f" | head -1)
        printf '%s\t%s\t%s\n' "$key" "$name" "$path"
    done <<< "$files"
}

# holder_dump: every write-directory holder as it stands right now, flattened
# onto one line each. Printed on a failure, because who holds the lock is the
# one clue a red run has to carry out of the workspace.
holder_dump() {
    local f
    while IFS= read -r f; do
        [ -n "$f" ] && printf '%s {%s}\n' "$f" "$(tr '\n' ' ' < "$f")"
    done < <(find "$WS/lock/wdir" -mindepth 2 -maxdepth 2 -name holder.info -print 2>/dev/null)
}

# one_tree_pair <stem-A> <stem-B> <events> <flag-A> <dir-A> <flag-B> <dir-B>:
# the two-leg protocol both "same tree, two spellings" cases share. Leg A
# takes the tree and holds it until its GO, so leg B has to wait — deterministically,
# because a stub only finishes on its GO, whatever the machine is doing. The
# failure reasons are printed here, through the case name run_case set, so
# the protocol and its evidence exist in exactly one copy.
one_tree_pair() {
    local stemA="$1" stemB="$2" ev="$3" flagA="$4" dirA="$5" flagB="$6" dirB="$7"
    local goA goB records holder_path want first
    goA=$(go_file "$case_name" A)
    goB=$(go_file "$case_name" B)
    leg "$stemA" "$stemA" "$goA" bash "$SELF" --stub A "$ev" "$goA" "$flagA" "$dirA"
    if ! await "$ev" "start A"; then
        fail "$case_name" "leg A never started: events=[$(cat "$ev" 2>/dev/null)]"
        return
    fi
    if ! records=$(holder_records 1); then
        fail "$case_name" "no single write-directory holder appeared: holders=[$(holder_dump)] events=[$(cat "$ev" 2>/dev/null)]"
        return
    fi
    holder_path=${records##*$'\t'}
    leg "$stemB" "$stemB" "$goB" bash "$SELF" --stub B "$ev" "$goB" "$flagB" "$dirB"
    # The wait line has to name the directory the holder recorded, which is
    # what shows B waiting for A's tree and not for something unrelated; the
    # trailing "(" makes the directory half of the line exact. This is the
    # write-directory lock's own first-round wording, so it cannot be confused
    # with a claim wait line or with the load-dependent repeats.
    want="LOCK $stemB: waiting for the write-directory lock on $holder_path ("
    if ! await "$stemB.console" "$want"; then
        fail "$case_name" "leg B never printed the write-directory wait line for $holder_path: console=[$(cat "$stemB.console" 2>/dev/null)] holders=[$(holder_dump)]"
        return
    fi
    release_leg "$goA"
    if ! await "$ev" "finish A" || ! await "$stemA.console" "GATE $stemA: PASS"; then
        fail "$case_name" "leg A never finished: console=[$(cat "$stemA.console" 2>/dev/null)]"
        return
    fi
    release_leg "$goB"
    if ! await "$ev" "finish B" || ! await "$stemB.console" "GATE $stemB: PASS"; then
        fail "$case_name" "leg B never finished: console=[$(cat "$stemB.console" 2>/dev/null)]"
        return
    fi
    # The event order, not any log line, is the proof that the two legs never
    # wrote the tree at the same time.
    local want_events="start A
finish A
start B
finish B"
    if [ "$(cat "$ev" 2>/dev/null)" != "$want_events" ]; then
        fail "$case_name" "legs not serialized: events=[$(tr '\n' ';' < "$ev" 2>/dev/null)]"
        return
    fi
    # Exactly one first-round wait line (the implementation prints it on the
    # waited==0 round). Whether there were also repeat lines depends on how
    # long B had to wait, which depends on machine load, so repeats are
    # deliberately not asserted (spec D-10).
    first=$(count_lines "$stemB.console" "$want")
    if [ "$first" -ne 1 ]; then
        fail "$case_name" "expected one write-directory wait line, found $first"
    else
        pass "$case_name"
    fi
}

# --- cases ------------------------------------------------------------------
# Run order is fixed (spec 八.3): the locking cases first, then the two that
# take no directory lock, so that a broken flag derivation shows up as a
# failure of the case that carries the mechanism rather than always as the
# print case. Later tasks insert their cases above these two.

case_a1_same_tree_spellings() {
    # The same tree named two ways: absolute, and relative to the leg's own
    # working directory (which is this workspace).
    local dir="$WS/t1"
    mkdir -p "$dir"
    one_tree_pair a1A a1B "$WS/a1.events" --build "$dir" --build t1
}

case_a2_same_tree_case() {
    local dir="$WS/t2"
    mkdir -p "$dir"
    if ! command -v cygpath > /dev/null 2>&1; then
        # A case-sensitive file system really does have two different
        # directories here, so there is nothing for the fold to reconcile.
        skip "$case_name" "no cygpath: this file system is case-sensitive"
        return
    fi
    # cygpath keeps the case it was given (measured), so the two spellings
    # below are two different strings that only norm_path's case fold can
    # bring to one key — drop that step and this case turns red. Leg B uses
    # the short -B flag too, so that flag has a guard beyond the print case.
    local absA absB
    absA=$(cygpath -ma "$dir")
    absB=$(printf '%s' "$absA" | tr 'A-Z' 'a-z')
    if [ "$absA" = "$absB" ]; then
        # Nothing to reconcile would make this a second copy of A1, so a
        # broken fold could pass unnoticed; say so instead of going green.
        skip "$case_name" "the two spellings are one string ($absA)"
        return
    fi
    one_tree_pair a2A a2B "$WS/a2.events" --build "$absA" -B "$absB"
}

case_a3_different_trees() {
    # Two legs writing two different trees have to overlap: keying the lock by
    # directory rather than by machine is the whole point of the mechanism. Leg
    # A names its tree with --build and leg B with --site-dir, because those are
    # the flags the real commands use (cmake --build, nlang_docs --site-dir) and
    # the mutation checks delete one arm at a time — pin the spelling here or a
    # deleted arm has no case it is supposed to turn red.
    local dirA="$WS/t1" dirB="$WS/t2"
    mkdir -p "$dirA" "$dirB"
    local nameA=a3A nameB=a3B stemA=a3A stemB=a3B
    local ev="$WS/a3.events" goA goB records n key="" name="" path=""
    local keyA="" keyB="" pathA="" pathB="" waitA waitB acqA acqB head2 tail2
    goA=$(go_file "$case_name" A)
    goB=$(go_file "$case_name" B)
    leg "$nameA" "$stemA" "$goA" bash "$SELF" --stub A "$ev" "$goA" --build "$dirA"
    if ! await "$ev" "start A"; then
        fail "$case_name" "leg A never started: events=[$(cat "$ev" 2>/dev/null)]"
        return
    fi
    leg "$nameB" "$stemB" "$goB" bash "$SELF" --stub B "$ev" "$goB" --site-dir "$dirB"
    if ! await "$ev" "start B"; then
        fail "$case_name" "leg B never started: console=[$(cat "$stemB.console" 2>/dev/null)] holders=[$(holder_dump)] events=[$(cat "$ev" 2>/dev/null)]"
        return
    fi
    # The mapping window: both legs are inside their stubs, no GO has been handed
    # out, so this is the only moment the case can see both claims at once. The
    # two key names go to the driver's variables here rather than being listed
    # again by the case that needs them, because that case has to write its
    # reverse-ordered argv before its own legs hold the locks.
    if ! records=$(holder_records 2); then
        fail "$case_name" "expected two write-directory holders, holders=[$(holder_dump)] events=[$(cat "$ev" 2>/dev/null)]"
        return
    fi
    n=0
    while IFS=$'\t' read -r key name path; do
        [ -n "$key" ] || continue
        n=$(( n + 1 ))
        # Each leg claimed its own tree. The holder count alone would not show a
        # flag arm wired to the wrong directory: a wrong but distinct directory
        # still gives two holders and still lets the legs run at the same time,
        # so only this pairing turns that write red. It fails together with the
        # count half when an arm is deleted outright (then leg B claims nothing
        # at all), and that joint failure is what makes the pair discriminating.
        case "$name:$path" in
            "$nameA":*/t1) keyA="$key"; pathA="$path" ;;
            "$nameB":*/t2) keyB="$key"; pathB="$path" ;;
            *) fail "$case_name" "holder $key says name=$name path=$path, expected $nameA for $dirA and $nameB for $dirB"; return ;;
        esac
    done <<< "$records"
    if [ "$n" -ne 2 ] || [ -z "$keyA" ] || [ -z "$keyB" ]; then
        fail "$case_name" "expected one holder per leg, found $n: records=[$(printf '%s\n' "$records" | tr '\n' ';')]"
        return
    fi
    a3_keys="$keyA"$'\n'"$keyB"
    a3_paths="$pathA"$'\n'"$pathB"
    # Neither leg waited: the two claims are for different keys. The negative
    # half is anchored on the directory lock's own first-round wording, because a
    # claim wait line would fail it for the wrong reason and the repeat lines
    # look the same for both lock kinds. The acquired lines are asserted as well:
    # a leg that claimed no directory also prints no wait line.
    waitA=$(count_lines "$stemA.console" "waiting for the write-directory lock on")
    waitB=$(count_lines "$stemB.console" "waiting for the write-directory lock on")
    acqA=$(count_lines "$stemA.console" "write-directory lock acquired after")
    acqB=$(count_lines "$stemB.console" "write-directory lock acquired after")
    if [ "$waitA" -ne 0 ] || [ "$waitB" -ne 0 ]; then
        fail "$case_name" "a different-tree leg waited: A=$waitA B=$waitB wait lines"
        return
    fi
    if [ "$acqA" -ne 1 ] || [ "$acqB" -ne 1 ]; then
        fail "$case_name" "expected one directory-lock acquired line per leg, found A=$acqA B=$acqB"
        return
    fi
    # Each leg's acquired line has to name the directory its own holder recorded
    # (spec 七: the directory in the log is the normalized path, the same string
    # as the holder's path= line). Comparing the two is how the test checks that
    # without copying the normalization recipe into itself.
    if [ "$(count_lines "$stemA.console" "($pathA)")" -ne 1 ] ||
       [ "$(count_lines "$stemB.console" "($pathB)")" -ne 1 ]; then
        fail "$case_name" "a leg acquired a directory other than its holder's: A=[$pathA] B=[$pathB]"
        return
    fi
    release_leg "$goA"
    release_leg "$goB"
    if ! await "$stemA.console" "GATE $nameA: PASS" || ! await "$stemB.console" "GATE $nameB: PASS"; then
        fail "$case_name" "a leg never printed its verdict: A=[$(cat "$stemA.console" 2>/dev/null)] B=[$(cat "$stemB.console" 2>/dev/null)]"
        return
    fi
    # Both starts before either finish, in either order within each pair: that is
    # "two trees do not serialize", stated about the event file rather than about
    # any timing.
    head2=$(head -n 2 "$ev" 2>/dev/null | LC_ALL=C sort | tr '\n' ';')
    tail2=$(tail -n 2 "$ev" 2>/dev/null | LC_ALL=C sort | tr '\n' ';')
    if [ "$(count_lines "$ev" "start ")" -ne 2 ] ||
       [ "$(count_lines "$ev" "finish ")" -ne 2 ] ||
       [ "$head2" != "start A;start B;" ] ||
       [ "$tail2" != "finish A;finish B;" ]; then
        fail "$case_name" "legs not overlapping: events=[$(tr '\n' ';' < "$ev" 2>/dev/null)]"
        return
    fi
    pass "$case_name"
}

case_a4_two_tree_vs_single() {
    # One leg claiming two directories, against one leg claiming one of them. The
    # two-directory leg's argv names its directories in the reverse of the claim
    # order this case expects, which is the crossing shape no single leg can
    # resolve by itself: only an order every leg shares settles it (spec D-5).
    if [ -z "$a3_keys" ] || [ -z "$a3_paths" ]; then
        fail "$case_name" "A3 left no key-to-directory mapping to order the argv by"
        return
    fi
    # Which key comes first is read off the keys themselves, never assumed from the
    # t1/t2 labels: a key is the first 16 hex digits of a hash over a mktemp
    # directory name, so which tree wins is a coin flip, and assuming it would
    # make the reverse-ordered argv below equal to the sorted order whenever the
    # assumption missed — the case would then be a no-op on those runs. LC_ALL=C is
    # also the comparison basis of the sort in acquire_wdirs, so the "reverse
    # order" premise cannot flip under some other locale.
    local -a a4_keys=() a4_paths=()
    mapfile -t a4_keys <<< "$a3_keys"
    mapfile -t a4_paths <<< "$a3_paths"
    if [ "${#a4_keys[@]}" -ne 2 ] || [ "${#a4_paths[@]}" -ne 2 ]; then
        fail "$case_name" "expected two mapped keys and paths, found ${#a4_keys[@]} and ${#a4_paths[@]}"
        return
    fi
    local early_key late_key early_dir late_dir first
    if [ "${a4_keys[0]}" = "${a4_keys[1]}" ]; then
        # Two holders means two distinct keys, so this cannot happen while A3
        # passed; said anyway, because equal keys would make the order below
        # unorderable rather than red.
        fail "$case_name" "A3's two lock keys are equal (${a4_keys[0]}): nothing to order"
        return
    fi
    first=$(printf '%s\n' "${a4_keys[0]}" "${a4_keys[1]}" | LC_ALL=C sort | head -1)
    if [ "$first" = "${a4_keys[0]}" ]; then
        early_key="${a4_keys[0]}"; late_key="${a4_keys[1]}"
        early_dir="${a4_paths[0]}"; late_dir="${a4_paths[1]}"
    else
        early_key="${a4_keys[1]}"; late_key="${a4_keys[0]}"
        early_dir="${a4_paths[1]}"; late_dir="${a4_paths[0]}"
    fi
    local nameM=a4M stemM=a4M nameS=a4S stemS=a4S
    local ev="$WS/a4.events" goM goS want acqM early_line late_line
    local want_events="start multi
finish multi
start single
finish single"
    goM=$(go_file "$case_name" multi)
    goS=$(go_file "$case_name" single)
    # Reverse-ordered argv: the later key's directory is named first, so a claim
    # order that just follows argv would claim late-then-early.
    leg "$nameM" "$stemM" "$goM" bash "$SELF" --stub multi "$ev" "$goM" --build "$late_dir" --site-dir "$early_dir"
    # The stub starts only once both directory locks are held, so this await is
    # what makes the two acquired lines read below already exist.
    if ! await "$ev" "start multi"; then
        fail "$case_name" "the two-directory leg never started: console=[$(cat "$stemM.console" 2>/dev/null)] holders=[$(holder_dump)]"
        return
    fi
    # The single-tree leg asks for the directory the two-directory leg claimed
    # last, so it has to queue. That wait line is this case's precondition, as in
    # the env case: waiting for it before handing out any GO is what keeps the
    # serialization order below from depending on how busy the machine is. The
    # --build spelling is pinned here as well, so that deleting that flag arm
    # turns this leg red instead of leaving it running unlocked by luck.
    leg "$nameS" "$stemS" "$goS" bash "$SELF" --stub single "$ev" "$goS" --build "$late_dir"
    want="LOCK $nameS: waiting for the write-directory lock on $late_dir ("
    if ! await "$stemS.console" "$want"; then
        fail "$case_name" "the single-tree leg never printed the write-directory wait line for $late_dir: console=[$(cat "$stemS.console" 2>/dev/null)] holders=[$(holder_dump)]"
        return
    fi
    release_leg "$goM"
    if ! await "$ev" "finish multi" || ! await "$stemM.console" "GATE $nameM: PASS"; then
        fail "$case_name" "the two-directory leg never finished: console=[$(cat "$stemM.console" 2>/dev/null)]"
        return
    fi
    # The claim order, read off the two acquired lines in the order they were
    # printed: ascending lock key. The "write-directory lock acquired" wording
    # keeps the claim lock's own acquired line out of the count, and each
    # directory is named by exactly one of the two lines.
    acqM=$(count_lines "$stemM.console" "write-directory lock acquired after")
    early_line=$(grep -n -F -m 1 -- "($early_dir)" "$stemM.console" 2>/dev/null | cut -d: -f1)
    late_line=$(grep -n -F -m 1 -- "($late_dir)" "$stemM.console" 2>/dev/null | cut -d: -f1)
    if [ "$acqM" -ne 2 ]; then
        fail "$case_name" "expected two directory-lock acquired lines, found $acqM: console=[$(cat "$stemM.console" 2>/dev/null)]"
        return
    fi
    if [ -z "$early_line" ] || [ -z "$late_line" ]; then
        fail "$case_name" "an acquired line is missing for one of the two directories: early=[$early_dir at line ${early_line:-none}] late=[$late_dir at line ${late_line:-none}]"
        return
    fi
    if [ "$early_line" -ge "$late_line" ]; then
        fail "$case_name" "claims are not in ascending lock-key order: key=$early_key ($early_dir) at line $early_line, key=$late_key ($late_dir) at line $late_line"
        return
    fi
    release_leg "$goS"
    if ! await "$ev" "finish single" || ! await "$stemS.console" "GATE $nameS: PASS"; then
        fail "$case_name" "the single-tree leg never finished: console=[$(cat "$stemS.console" 2>/dev/null)]"
        return
    fi
    if [ "$(cat "$ev" 2>/dev/null)" != "$want_events" ]; then
        fail "$case_name" "legs not serialized: events=[$(tr '\n' ';' < "$ev" 2>/dev/null)]"
        return
    fi
    pass "$case_name"
}

case_a5_env_write_dir() {
    # One directory reached two ways: leg A through argv, leg B through an inline
    # NLANG_GATE_WRITE_DIR with no flag at all. Claims are keyed by the
    # normalized path, so the two sources have to collide; were the environment
    # channel ignored, leg B would run unlocked and both legs would write one
    # tree at once.
    local dir="$WS/t3"
    mkdir -p "$dir"
    local nameA=a5A nameB=a5B stemA=a5A stemB=a5B
    local ev="$WS/a5.events" goA goB records holder_path want
    goA=$(go_file "$case_name" A)
    goB=$(go_file "$case_name" B)
    leg "$nameA" "$stemA" "$goA" bash "$SELF" --stub A "$ev" "$goA" --build "$dir"
    if ! await "$ev" "start A"; then
        fail "$case_name" "leg A never started: events=[$(cat "$ev" 2>/dev/null)]"
        return
    fi
    if ! records=$(holder_records 1); then
        fail "$case_name" "no write-directory holder for leg A: holders=[$(holder_dump)] events=[$(cat "$ev" 2>/dev/null)]"
        return
    fi
    holder_path=${records##*$'\t'}
    leg_env "$nameB" "$stemB" "$goB" "$dir" bash "$SELF" --stub B "$ev" "$goB"
    # This wait line is the case's precondition, not one of its assertions: the
    # stub only finishes on its GO, so leg B necessarily started while A still
    # held the directory, and a working directory lock has to print this line.
    # Waiting for it before releasing A is what keeps the case from degrading
    # into something that depends on how busy the machine is.
    want="LOCK $nameB: waiting for the write-directory lock on $holder_path ("
    if ! await "$stemB.console" "$want"; then
        fail "$case_name" "leg B never printed the write-directory wait line for $holder_path: console=[$(cat "$stemB.console" 2>/dev/null)] holders=[$(holder_dump)]"
        return
    fi
    release_leg "$goA"
    if ! await "$ev" "finish A" || ! await "$stemA.console" "GATE $nameA: PASS"; then
        fail "$case_name" "leg A never finished: console=[$(cat "$stemA.console" 2>/dev/null)]"
        return
    fi
    release_leg "$goB"
    if ! await "$ev" "finish B" || ! await "$stemB.console" "GATE $nameB: PASS"; then
        fail "$case_name" "leg B never finished: console=[$(cat "$stemB.console" 2>/dev/null)]"
        return
    fi
    # Leg B's own acquired line has to name the directory A's holder recorded:
    # the two sources produced one key. The closing parenthesis keeps this off
    # the wait line, which ends "<dir> (<holder>)" instead.
    if [ "$(count_lines "$stemB.console" "($holder_path)")" -ne 1 ]; then
        fail "$case_name" "leg B acquired a directory other than $holder_path: console=[$(cat "$stemB.console" 2>/dev/null)]"
        return
    fi
    local want_events="start A
finish A
start B
finish B"
    if [ "$(cat "$ev" 2>/dev/null)" != "$want_events" ]; then
        fail "$case_name" "legs not serialized: events=[$(tr '\n' ';' < "$ev" 2>/dev/null)]"
        return
    fi
    pass "$case_name"
}

case_a6_no_write_dir() {
    local name=a6 stem=a6
    # No directory flag at all, and the env channel is unset above: the only
    # way this leg can pass is by reporting that no lock was taken because
    # nothing was derived.
    leg "$name" "$stem" "" bash -c "exit 0"
    if ! await "$stem.console" "GATE $name: PASS"; then
        fail "$case_name" "leg never printed its verdict: $(cat "$stem.console" 2>/dev/null)"
        return
    fi
    local warned
    warned=$(count_lines "$stem.console" "no write directory derived")
    if [ "$warned" -ne 1 ]; then
        fail "$case_name" "expected exactly one 'no write directory derived' line, found $warned"
    else
        pass "$case_name"
    fi
}

# The print mode must fold every spelling of one directory onto one lock key;
# the thirteen spellings below are listed in the plan because each one is a
# separate arm of the flag set (four long flags, one short flag, the '=' form
# of each long flag, the relative form, the backslash form, and the env
# channel).
case_a7_print_write_dirs() {
    local dir="$WS/t1"
    mkdir -p "$dir"
    local abs="$dir"        # mktemp/pwd already gave the POSIX absolute form
    local rel="t1"          # the leg CWD is this workspace
    local bs=""
    # The Windows spelling a person pastes from Explorer. tr is the pinned
    # derivation: sed and ${x//...} double the backslashes here. cygpath -m
    # does not absolutize, so $dir has to be absolute already. The backslash
    # spelling exists only where cygpath does: on a POSIX host there is no
    # second spelling to fold, so the arm is skipped instead of feeding
    # cygpath's stderr into an empty run (the box died exactly that way,
    # mirroring how case A2 skips its case-folding arm).
    if command -v cygpath > /dev/null 2>&1; then
        bs=$(cygpath -m "$dir" | tr '/' '\\')
    fi

    local -a spellings=() lines=() rcs=()
    local tag rc line
    # a7_run <tag> <args...>: one print-mode run, captured separately.
    a7_run() {
        tag="$1"; shift
        bash "$GATE_SH" --print-write-dirs "$@" > "a7-$tag.out" 2> "a7-$tag.err"
        rc=$?
        line=$(grep -E -m 1 '^key [0-9a-f]{16} path ' -- "a7-$tag.out" 2>/dev/null)
        spellings+=("$tag"); rcs+=("$rc"); lines+=("$line")
    }
    a7_run build-abs --build "$abs"
    a7_run build-rel --build "$rel"
    a7_run build-eq "--build=$abs"
    a7_run bglue "-B$abs"
    a7_run bspace -B "$abs"
    if [ -n "$bs" ]; then
        a7_run build-bs --build "$bs"
    fi
    a7_run test-dir --test-dir "$abs"
    a7_run test-dir-eq "--test-dir=$abs"
    a7_run site-dir --site-dir "$abs"
    a7_run site-dir-eq "--site-dir=$abs"
    a7_run workdir --workdir "$abs"
    a7_run workdir-eq "--workdir=$abs"
    local env_line env_rc
    env_line=$(NLANG_GATE_WRITE_DIR="$abs" bash "$GATE_SH" --print-write-dirs 2> "a7-env.err")
    env_rc=$?
    spellings+=("env"); rcs+=("$env_rc"); lines+=("$env_line")

    local i bad="" seen=""
    for i in "${!spellings[@]}"; do
        tag=${spellings[$i]}; rc=${rcs[$i]}; line=${lines[$i]}
        if [ "$rc" -ne 0 ]; then
            bad="$bad $tag(rc=$rc)"
            continue
        fi
        if [ -z "$line" ]; then
            bad="$bad $tag(no-key-line)"
            continue
        fi
        # The path half has to be absolute: a spelling that does not get
        # absolutized would lock a different directory while still printing a
        # key, which is exactly how a silent parallel build starts.
        case ${line#* path } in
            /*|[A-Za-z]:/*) ;;
            *) bad="$bad $tag(relative-path)"; continue ;;
        esac
        if [ -z "$seen" ]; then
            seen="$line"
        elif [ "$line" != "$seen" ]; then
            bad="$bad $tag(different-line)"
        fi
    done
    if [ -n "$bad" ]; then
        fail "$case_name" "spellings that did not converge:$bad (first line: ${seen:-none})"
    else
        pass "$case_name"
    fi
}

# The usage line is the only documentation a person who mistypes the
# invocation actually reads, and --print-write-dirs is an advertised way to run
# gate.sh (the docs-build legs and the configure-time probe both use it), so it
# has to be named there (spec 九).
case_a8_usage_lists_print_mode() {
    local err=a8-usage.err rc
    # A bare call has no name, no stem and no command, so usage() is the only
    # path it can take; usage goes to stderr, like the other error output.
    bash "$GATE_SH" > a8-usage.out 2> "$err"
    rc=$?
    if [ "$rc" -ne 64 ]; then
        fail "$case_name" "bare invocation should exit 64, got $rc"
        return
    fi
    if [ "$(count_lines "$err" "--print-write-dirs")" -ne 1 ]; then
        fail "$case_name" "usage does not mention --print-write-dirs: $(tr '\n' ';' < "$err" 2>/dev/null)"
    else
        pass "$case_name"
    fi
}

# A missing lock key is the one derivation failure the exit code cannot see: the
# directory is real and sha256sum succeeded, it just printed no digest (a tool
# shadowed by a stub, a digest tool mid-update). The leg has to run anyway —
# that is the same degradation policy as an undervivable directory (spec D-7) —
# but it has to say so, naming the directory that is going unlocked.
case_a9_no_digest_warning() {
    local name=a9 stem=a9 dir="$WS/t9" bin="$WS/bin-a9"
    mkdir -p "$dir" "$bin"
    # The normalized path the warning has to name, taken from the print mode
    # with the real digest tool: reusing gate.sh's own recipe here keeps the
    # test from carrying a second copy of the normalization (spec 八.2).
    local want_path
    want_path=$(bash "$GATE_SH" --print-write-dirs --build "$dir" 2> "$stem.print.err")
    want_path=${want_path#* path }
    if [ -z "$want_path" ]; then
        fail "$case_name" "print mode gave no path for $dir: $(cat "$stem.print.err" 2>/dev/null)"
        return
    fi
    printf '#!/usr/bin/env bash\nexit 0\n' > "$bin/sha256sum"
    chmod +x "$bin/sha256sum"
    # PATH is set for this one call only, and on the same line as the command
    # (exporting it would re-point every later leg) — the same reason leg_env()
    # cannot go through leg(). sha256sum has exactly one consumer in gate.sh
    # (wdir_key), so the stub cannot be quietly reached through by the wrapped
    # command, which is a `bash -c` that ignores the two
    # tokens the derivation still has to read. The leg is awaited on the suite's
    # own deadline rather than run in the foreground, because the defect this
    # case pins is a leg that never reaches its verdict: with an empty key half
    # (read strips a leading tab) the path landed in $key and the leg waited for
    # a lock directory that could never be created.
    PATH="$bin:$PATH" bash "$GATE_SH" "$name" "$stem" \
        bash -c 'exit 0' ignore --build "$dir" > "$stem.console" 2>&1 &
    local leg_pid=$!
    if ! await "$stem.console" "GATE $name: PASS"; then
        # Nothing releases a leg stuck in the acquire loop — the lock directory
        # it waits for can never exist, so no stale takeover will ever fire — and
        # fail() waits for every leg of the case. Killing it keeps a red run to
        # this case instead of hanging the suite.
        kill "$leg_pid" 2>/dev/null
        wait "$leg_pid" 2>/dev/null
        fail "$case_name" "no PASS verdict with a missing digest: $(tr '\n' ';' < "$stem.console" 2>/dev/null)"
        return
    fi
    local warned
    warned=$(count_lines "$stem.console" "no lock key for")
    if [ "$warned" -ne 1 ]; then
        fail "$case_name" "expected exactly one 'no lock key for' line, found $warned: $(tr '\n' ';' < "$stem.console" 2>/dev/null)"
    elif ! grep -F -q -e "no lock key for $want_path" -- "$stem.console"; then
        fail "$case_name" "warning does not name $want_path: $(tr '\n' ';' < "$stem.console" 2>/dev/null)"
    elif ! holder_records 0 > /dev/null; then
        fail "$case_name" "a lock got claimed under an empty key: $(holder_dump | tr '\n' ';')"
    else
        pass "$case_name"
    fi
}

# The named-resource claim lock (gate timing D-11) is the third lock kind on
# the same two-step shape, so these cases reuse the GO protocol unchanged and
# assert gate.sh's claim wording family only: "claim <name> acquired after",
# "waiting for the claim <name> in <lock root> (…", "claim <name> released"
# and "taking over the claim <name> held …". The write-directory probes above
# stay exactly as they are; the claim axis comes on top.
case_a13_claim_serialize() {
    # Two legs naming the same claim never run their commands at once,
    # whatever directories they write — that is the whole nide-gui window
    # rule between batches. Neither leg carries a write-directory flag, so
    # the only lock they can collide on is the claim, and every wait line
    # below carries the claim wording rather than the directory wording
    # (which is what keeps this case apart from A5's assertions).
    local nameA=a13A nameB=a13B stemA=a13A stemB=a13B
    local ev="$WS/a13.events" goA goB want first acquired
    goA=$(go_file "$case_name" A)
    goB=$(go_file "$case_name" B)
    leg_claim "$nameA" "$stemA" "$goA" nide-gui bash "$SELF" --stub A "$ev" "$goA"
    if ! await "$ev" "start A"; then
        fail "$case_name" "leg A never started: events=[$(cat "$ev" 2>/dev/null)]"
        return
    fi
    if ! claim_holder_records 1 > /dev/null; then
        fail "$case_name" "no single claim holder appeared: [$(claim_holder_dump | tr '\n' ';')]"
        return
    fi
    leg_claim "$nameB" "$stemB" "$goB" nide-gui bash "$SELF" --stub B "$ev" "$goB"
    # Precondition as in A5: B started while A still held the claim, so a
    # working claim lock has to print this first-round line before anything
    # is released — no timing assumption (spec D-10). The trailing "("
    # pins the directory half; the repeats say "still waiting" instead, so
    # counting this string stays at one.
    want="LOCK $nameB: waiting for the claim nide-gui in $WS/lock ("
    if ! await "$stemB.console" "$want"; then
        fail "$case_name" "leg B never printed the claim wait line: console=[$(cat "$stemB.console" 2>/dev/null)] holders=[$(claim_holder_dump | tr '\n' ';')]"
        return
    fi
    release_leg "$goA"
    if ! await "$stemA.console" "LOCK $nameA: claim nide-gui released" || \
       ! await "$stemA.console" "GATE $nameA: PASS"; then
        fail "$case_name" "leg A never released and finished: console=[$(cat "$stemA.console" 2>/dev/null)]"
        return
    fi
    release_leg "$goB"
    if ! await "$ev" "finish B" || ! await "$stemB.console" "GATE $nameB: PASS"; then
        fail "$case_name" "leg B never finished: console=[$(cat "$stemB.console" 2>/dev/null)]"
        return
    fi
    local want_events="start A
finish A
start B
finish B"
    if [ "$(cat "$ev" 2>/dev/null)" != "$want_events" ]; then
        fail "$case_name" "legs not serialized: events=[$(tr '\n' ';' < "$ev" 2>/dev/null)]"
        return
    fi
    first=$(count_lines "$stemB.console" "$want")
    acquired=$(count_lines "$stemB.console" "claim nide-gui acquired after")
    if [ "$first" -ne 1 ]; then
        fail "$case_name" "expected one claim wait line, found $first"
    elif [ "$acquired" -ne 1 ]; then
        fail "$case_name" "leg B never printed its claim acquired line, found $acquired"
    else
        pass "$case_name"
    fi
}

case_a14_claim_distinct_resources() {
    # Different claim names are no mutex — the other half of the D-11 rule,
    # and the half a broken name-to-directory mapping would turn into one
    # global lock. Both stubs hold their claim until their GO, so the
    # overlap window is exactly as wide as the driver keeps it: B reaching
    # its start line while A still holds the holder file is the proof.
    local nameA=a14A nameB=a14B stemA=a14A stemB=a14B
    local ev="$WS/a14.events" goA goB records pairing waitA waitB head2
    goA=$(go_file "$case_name" A)
    goB=$(go_file "$case_name" B)
    leg_claim "$nameA" "$stemA" "$goA" nide-gui bash "$SELF" --stub A "$ev" "$goA"
    if ! await "$ev" "start A"; then
        fail "$case_name" "leg A never started: events=[$(cat "$ev" 2>/dev/null)]"
        return
    fi
    leg_claim "$nameB" "$stemB" "$goB" display-server bash "$SELF" --stub B "$ev" "$goB"
    if ! await "$ev" "start B"; then
        fail "$case_name" "leg B never started while A held another claim: console=[$(cat "$stemB.console" 2>/dev/null)] holders=[$(claim_holder_dump | tr '\n' ';')]"
        return
    fi
    if ! records=$(claim_holder_records 2); then
        fail "$case_name" "expected two claim holders, one per resource: [$(claim_holder_dump | tr '\n' ';')]"
        return
    fi
    # The pairing, not just the count: display-server claimed under its own
    # name (a mapping to a shared directory would leave one holder and
    # serialize the legs, which the start-while-held line above already
    # refutes; a mapping to the wrong names is refuted only here).
    pairing=$(printf '%s\n' "$records" | LC_ALL=C sort | tr '\n' ';')
    if [ "$pairing" != "display-server	$nameB;nide-gui	$nameA;" ]; then
        fail "$case_name" "claim holders not paired: [$pairing]"
        return
    fi
    waitA=$(count_lines "$stemA.console" "waiting for the claim")
    waitB=$(count_lines "$stemB.console" "waiting for the claim")
    if [ "$waitA" -ne 0 ] || [ "$waitB" -ne 0 ]; then
        fail "$case_name" "different claims waited anyway: A=$waitA B=$waitB"
        return
    fi
    head2=$(head -2 "$ev" 2>/dev/null | tr '\n' ';')
    if [ "$head2" != "start A;start B;" ] && [ "$head2" != "start B;start A;" ]; then
        fail "$case_name" "legs did not overlap: events head=[$head2]"
        return
    fi
    release_leg "$goA"
    release_leg "$goB"
    if ! await "$stemA.console" "GATE $nameA: PASS" || \
       ! await "$stemB.console" "GATE $nameB: PASS"; then
        fail "$case_name" "a leg never reached its verdict: A=[$(cat "$stemA.console" 2>/dev/null)] B=[$(cat "$stemB.console" 2>/dev/null)]"
        return
    fi
    pass "$case_name"
}

case_a15_claim_stale_takeover() {
    # The two shapes a killed gate leaves a claim in (the two-step
    # mkdir-then-holder is the same for both lock kinds): a holder whose
    # started= line is older than the threshold, and a flag directory with
    # no holder file at all — killed between the mkdir and the write, with
    # the creation time left on the directory. A fresh leg naming both has
    # to take each over with its named line and run without waiting.
    # resA carries no pid line at all: the liveness probe returns ALIVE
    # before it ever reaches the boot arm or the ps table — the boot arm
    # sits EARLIER in holder_alive than the identity check and fires on
    # started= alone, so on a machine up for less than 300s a started=
    # of now-300 predates the derived boot and flips the takeover to
    # the probe path with the suffix (a clock-dependent false red the
    # first fix's live-identity rewrite still had: the boot arm never
    # consults the identity fields). No pid line makes the verdict
    # uptime-independent, so the takeover can only come from the age
    # path — which is what keeps this case pinned on the started= age
    # computation (a parsing regression there turns this red instead of
    # silently routing through the probe). Both takeovers are age-cap
    # takeovers of live-verdict holders, so neither line may carry the
    # probe's "(holder not alive)" suffix.
    local resA=a15-dead resB=a15-noholder name=a15 stem=a15 rc waits suffix_lines
    mkdir -p "$WS/lock/claim/$resA" "$WS/lock/claim/$resB"
    printf 'name=dead-gate\nstarted=%s\ndir=/nowhere\ncmd=sleep 999999\n' \
        "$(( $(date +%s) - 300 ))" > "$WS/lock/claim/$resA/holder.info"
    touch -t 202001010000 "$WS/lock/claim/$resB"
    # NLANG_GATE_STALE_S rides this one call only (the same per-command
    # placement as every other leg environment here): waiting out the
    # shipped three-hour threshold would spend the global budget on one
    # case.
    NLANG_GATE_STALE_S=60 bash "$GATE_SH" --claim "$resA" \
        --claim "$resB" "$name" "$stem" bash -c 'exit 0' > "$stem.console" 2>&1
    rc=$?
    if [ "$rc" -ne 0 ]; then
        fail "$case_name" "takeover leg exited rc=$rc: console=[$(tr '\n' ';' < "$stem.console" 2>/dev/null)]"
        return
    fi
    if ! grep -F -q -- "taking over the claim $resA held" "$stem.console"; then
        fail "$case_name" "no taking-over line for the stale holder: console=[$(tr '\n' ';' < "$stem.console" 2>/dev/null)]"
        return
    fi
    if ! grep -F -q -- "taking over the claim $resB held" "$stem.console" || \
       ! grep -F -q -- "unknown holder" "$stem.console"; then
        fail "$case_name" "no unknown-holder takeover for the holderless flag: console=[$(tr '\n' ';' < "$stem.console" 2>/dev/null)]"
        return
    fi
    suffix_lines=$(grep -c "taking over the claim .* not alive" "$stem.console")
    if [ "$suffix_lines" -ne 0 ]; then
        fail "$case_name" "age-cap takeovers carry the not-alive suffix (the suffix belongs to the probe path only): console=[$(tr '\n' ';' < "$stem.console" 2>/dev/null)]"
        return
    fi
    # Took over, did not queue: no claim wait line at all, and both claims
    # went out through the release wording again.
    waits=$(count_lines "$stem.console" "waiting for the claim")
    if [ "$waits" -ne 0 ]; then
        fail "$case_name" "stale claims were waited on instead of taken over: console=[$(tr '\n' ';' < "$stem.console" 2>/dev/null)]"
        return
    fi
    if ! grep -F -q -- "claim $resA released" "$stem.console" || \
       ! grep -F -q -- "claim $resB released" "$stem.console"; then
        fail "$case_name" "taken-over claims not released in order: console=[$(tr '\n' ';' < "$stem.console" 2>/dev/null)]"
        return
    fi
    pass "$case_name"
}

# holder_alive probe contract (the 2026-12-06 power-loss incident): a lock
# whose holder is provably dead must not wait out the full LOCK_STALE_S.
# The seven cases below pin the probe outcomes separately so the fail-safe
# direction (uncertainty counts as alive) stays testable on its own. The
# dead-holder cases set NLANG_GATE_STALE_S=999999 so ONLY the liveness
# path can take over — under the pre-fix protocol the takeover never
# fires and the case times out at the deadline (RED), after the fix it
# fires within two poll cycles.
make_wdir_lock() { # make_wdir_lock <key> <holder-info-file-text>
    mkdir -p "$WS/lock/wdir/$1"
    printf '%s' "$2" > "$WS/lock/wdir/$1/holder.info"
}
# The lock key is the hash of the NORMALIZED directory spelling, and the
# normalization recipe (cygpath, case) belongs to gate.sh alone — a second
# copy here would drift and hand the case a key the leg never consults.
# --print-write-dirs prints gate.sh's own key for the directory, so the
# fabricated holder lands exactly where the waiting leg will look.
# Returns two tokens — "<hex-key> path" — cut from gate.sh's own
# "key <hex> path <dir>" line (the "path" token is gate.sh's literal
# word, not the directory; callers take the key with ${key%% *}).
wdir_key_via_gate() { # wdir_key_via_gate <dir> -> "<hex-key> path"
    local out
    out=$(NLANG_GATE_WRITE_DIR="$1" bash "$GATE_SH" --print-write-dirs true 2>/dev/null)
    printf '%s\n' "$out" | awk '/^key /{print $2" "$3; exit}'
}

case_a21_dead_holder_taken_over() {
    # A holder file whose pid is not in the pid table (dead process, the
    # shape a machine reboot or a hard kill leaves) is taken over by the
    # second poll cycle even with LOCK_STALE_S effectively disabled.
    local dir="$WS/t21" key stem=a21 name=a21-takeover rc waits
    mkdir -p "$dir"
    key=$(wdir_key_via_gate "$dir")
    key=${key%% *}
    make_wdir_lock "$key" \
"name=dead-leg
pid=99999
winpid=99998
started=$(date +%s)
dir=$dir
cmd=killed by power loss
path=$dir
"
    # Bounded window: under the pre-fix protocol no takeover path can
    # fire (the age cap is disabled), so the leg would wait forever; the
    # 30s hard ceiling turns "never taken over" into a bounded red.
    NLANG_GATE_STALE_S=999999 NLANG_GATE_WRITE_DIR=$dir \
        timeout 30 bash "$GATE_SH" "$name" "$stem" bash -c 'exit 0' \
        > "$stem.console" 2>&1
    rc=$?
    if [ "$rc" -eq 124 ]; then
        fail "$case_name" "dead holder never taken over within 30s (liveness probe missing): console=[$(tr '\n' ';' < "$stem.console" 2>/dev/null)]"
        return
    fi
    if [ "$rc" -ne 0 ]; then
        fail "$case_name" "takeover leg exited rc=$rc: console=[$(tr '\n' ';' < "$stem.console" 2>/dev/null)]"
        return
    fi
    if ! grep -F -q -- "taking over the write-directory lock on" "$stem.console" || \
       ! grep -F -q -- "(holder not alive)" "$stem.console"; then
        fail "$case_name" "no not-alive takeover line for the dead holder: console=[$(tr '\n' ';' < "$stem.console" 2>/dev/null)]"
        return
    fi
    waits=$(count_lines "$stem.console" "still waiting")
    if [ "$waits" -ne 0 ]; then
        fail "$case_name" "dead holder was waited on instead of taken over: console=[$(tr '\n' ';' < "$stem.console" 2>/dev/null)]"
        return
    fi
    pass "$case_name"
}

case_a22_live_holder_not_stolen() {
    # A holder whose pid IS the running selftest shell itself ($$ + the
    # shell's true winpid, read with the read builtin — $(cat) would
    # record cat's own winpid) must never be taken over by the liveness
    # path — the false-kill guard. LOCK_STALE_S stays at the shipped 3h
    # value on purpose: no takeover path may fire at all.
    local dir="$WS/t22" key stem=a22 name=a22-live rc holder_winpid
    mkdir -p "$dir"
    key=$(wdir_key_via_gate "$dir")
    key=${key%% *}
    read -r holder_winpid < /proc/self/winpid 2>/dev/null || holder_winpid=""
    make_wdir_lock "$key" \
"name=live-leg
pid=$$
winpid=$holder_winpid
started=$(date +%s)
dir=$PWD
cmd=this very selftest shell
path=$dir
"
    # The leg must queue, not take over: run it under a hard 10s ceiling
    # (the shell timeout command, not a gate knob) and require that it
    # never printed a takeover line within that window. The holder is
    # removed after the probe so the workspace stays clean.
    NLANG_GATE_WRITE_DIR=$dir timeout 10 \
        bash "$GATE_SH" "$name" "$stem" \
        bash -c 'exit 0' > "$stem.console" 2>&1
    rc=$?
    if grep -F -q -- "taking over the write-directory lock on" "$stem.console"; then
        rm -rf "$WS/lock/wdir/$key"
        fail "$case_name" "live holder was taken over (false kill): console=[$(tr '\n' ';' < "$stem.console" 2>/dev/null)]"
        return
    fi
    if [ "$rc" -ne 124 ]; then
        rm -rf "$WS/lock/wdir/$key"
        fail "$case_name" "leg exited rc=$rc (the 10s window must cut it off still waiting): console=[$(tr '\n' ';' < "$stem.console" 2>/dev/null)]"
        return
    fi
    rm -rf "$WS/lock/wdir/$key"
    pass "$case_name"
}

case_a23_reused_pid_taken_over() {
    # A holder row whose pid exists but with a different winpid is a
    # REUSED pid (the original holder died long ago): taken over like a
    # dead one, by the identity check, with the age cap still disabled.
    local dir="$WS/t23" key stem=a23 name=a23-reused rc waits
    mkdir -p "$dir"
    key=$(wdir_key_via_gate "$dir")
    key=${key%% *}
    make_wdir_lock "$key" \
"name=reused-leg
pid=$$
winpid=1
started=$(date +%s)
dir=$PWD
cmd=pid recycled by the OS
path=$dir
"
    NLANG_GATE_STALE_S=999999 NLANG_GATE_WRITE_DIR=$dir \
        timeout 30 bash "$GATE_SH" "$name" "$stem" bash -c 'exit 0' \
        > "$stem.console" 2>&1
    rc=$?
    if [ "$rc" -eq 124 ]; then
        fail "$case_name" "reused-pid holder never taken over within 30s (identity check missing): console=[$(tr '\n' ';' < "$stem.console" 2>/dev/null)]"
        return
    fi
    if [ "$rc" -ne 0 ]; then
        fail "$case_name" "takeover leg exited rc=$rc: console=[$(tr '\n' ';' < "$stem.console" 2>/dev/null)]"
        return
    fi
    if ! grep -F -q -- "taking over the write-directory lock on" "$stem.console" || \
       ! grep -F -q -- "(holder not alive)" "$stem.console"; then
        fail "$case_name" "no not-alive takeover line for the reused-pid holder: console=[$(tr '\n' ';' < "$stem.console" 2>/dev/null)]"
        return
    fi
    waits=$(count_lines "$stem.console" "still waiting")
    if [ "$waits" -ne 0 ]; then
        fail "$case_name" "reused-pid holder was waited on instead of taken over: console=[$(tr '\n' ';' < "$stem.console" 2>/dev/null)]"
        return
    fi
    pass "$case_name"
}

case_a24_boot_proof_overrides_identity() {
    # The boot proof outranks a convincing live identity: a holder whose
    # pid and winpid both belong to THIS running shell but whose started=
    # predates the system boot is dead — no process outlives the reboot
    # that cleared the pid table. This is the terminal shape the
    # 2026-12-06 power-loss incident can leave (a dead pid recycled into
    # a fully convincing live identity), so the boot arm must fire even
    # when the identity check would say alive.
    # started=1 (1970-01-01) predates any machine's boot, taken without
    # the test deriving the boot epoch itself — no /proc/uptime read, no
    # copy of the probe's recipe (the key-hash discipline: a second copy
    # would drift). The takeover line's age is now-1 seconds, which also
    # passes the disabled threshold — so if the boot arm were deleted,
    # the age path would take over WITHOUT the suffix and this case's
    # suffix assertion is what turns red, pinning that the boot arm made
    # the call (and, in the fixed code, that the probe path outranks the
    # age path in the sweep branches).
    local dir="$WS/t24" key stem=a24 name=a24-preboot rc waits
    mkdir -p "$dir"
    key=$(wdir_key_via_gate "$dir")
    key=${key%% *}
    read -r holder_winpid < /proc/self/winpid 2>/dev/null || holder_winpid=""
    make_wdir_lock "$key" \
"name=preboot-leg
pid=$$
winpid=$holder_winpid
started=1
dir=$PWD
cmd=started before any machine's boot
path=$dir
"
    NLANG_GATE_STALE_S=999999 NLANG_GATE_WRITE_DIR=$dir \
        timeout 30 bash "$GATE_SH" "$name" "$stem" bash -c 'exit 0' \
        > "$stem.console" 2>&1
    rc=$?
    if [ "$rc" -eq 124 ]; then
        fail "$case_name" "pre-boot holder never taken over within 30s (boot proof missing or ranked below the identity check): console=[$(tr '\n' ';' < "$stem.console" 2>/dev/null)]"
        return
    fi
    if [ "$rc" -ne 0 ]; then
        fail "$case_name" "takeover leg exited rc=$rc: console=[$(tr '\n' ';' < "$stem.console" 2>/dev/null)]"
        return
    fi
    if ! grep -F -q -- "taking over the write-directory lock on" "$stem.console" || \
       ! grep -F -q -- "(holder not alive)" "$stem.console"; then
        fail "$case_name" "no not-alive takeover line for the pre-boot holder: console=[$(tr '\n' ';' < "$stem.console" 2>/dev/null)]"
        return
    fi
    waits=$(count_lines "$stem.console" "still waiting")
    if [ "$waits" -ne 0 ]; then
        fail "$case_name" "pre-boot holder was waited on instead of taken over: console=[$(tr '\n' ';' < "$stem.console" 2>/dev/null)]"
        return
    fi
    pass "$case_name"
}

case_a25_legacy_holder_no_winpid_waits() {
    # A pre-fix remnant whose pid row IS present but that carries no
    # winpid= line is not adjudicable: the pid may have been recycled
    # onto this unrelated live process. Uncertainty counts as ALIVE —
    # the age cap stays its only takeover path (with the age cap
    # disabled here, that means no takeover at all).
    local dir="$WS/t25" key stem=a25 name=a25-legacy rc
    mkdir -p "$dir"
    key=$(wdir_key_via_gate "$dir")
    key=${key%% *}
    make_wdir_lock "$key" \
"name=legacy-leg
pid=$$
started=$(date +%s)
dir=$PWD
cmd=pre-fix remnant on a possibly recycled pid
path=$dir
"
    NLANG_GATE_STALE_S=999999 NLANG_GATE_WRITE_DIR=$dir \
        timeout 12 bash "$GATE_SH" "$name" "$stem" bash -c 'exit 0' \
        > "$stem.console" 2>&1
    rc=$?
    if grep -F -q -- "taking over the write-directory lock on" "$stem.console"; then
        rm -rf "$WS/lock/wdir/$key"
        fail "$case_name" "unadjudicable holder was taken over (uncertainty must count as alive): console=[$(tr '\n' ';' < "$stem.console" 2>/dev/null)]"
        return
    fi
    if [ "$rc" -ne 124 ]; then
        rm -rf "$WS/lock/wdir/$key"
        fail "$case_name" "leg exited rc=$rc (the 12s window must cut it off still waiting): console=[$(tr '\n' ';' < "$stem.console" 2>/dev/null)]"
        return
    fi
    rm -rf "$WS/lock/wdir/$key"
    pass "$case_name"
}

case_a26_probe_failure_counts_alive() {
    # A probe that produces no output is a probe ERROR, not a death
    # proof: the leg runs with a ps that prints nothing at all (the
    # missing-binary / fork-failure / crashed-probe shapes), and the
    # live holder must still not be taken over. Pins the fail-safe
    # direction against the case where "ps said nothing" is mistaken
    # for "ps found no row" — with the age cap disabled, that mistake
    # would take over on the first sweep.
    local dir="$WS/t26" key stem=a26 name=a26-probeerr rc stub_dir holder_winpid
    mkdir -p "$dir"
    key=$(wdir_key_via_gate "$dir")
    key=${key%% *}
    read -r holder_winpid < /proc/self/winpid 2>/dev/null || holder_winpid=""
    make_wdir_lock "$key" \
"name=live-under-broken-probe
pid=$$
winpid=$holder_winpid
started=$(date +%s)
dir=$PWD
cmd=this very selftest shell
path=$dir
"
    stub_dir="$WS/t26-stub"
    mkdir -p "$stub_dir"
    printf '#!/bin/sh\nexit 0\n' > "$stub_dir/ps"
    chmod +x "$stub_dir/ps"
    PATH="$stub_dir:$PATH" NLANG_GATE_STALE_S=999999 \
        NLANG_GATE_WRITE_DIR=$dir timeout 12 bash "$GATE_SH" "$name" "$stem" \
        bash -c 'exit 0' > "$stem.console" 2>&1
    rc=$?
    if grep -F -q -- "taking over the write-directory lock on" "$stem.console"; then
        rm -rf "$WS/lock/wdir/$key"
        fail "$case_name" "live holder taken over under a failed probe (probe error must count as alive): console=[$(tr '\n' ';' < "$stem.console" 2>/dev/null)]"
        return
    fi
    if [ "$rc" -ne 124 ]; then
        rm -rf "$WS/lock/wdir/$key"
        fail "$case_name" "leg exited rc=$rc (the 12s window must cut it off still waiting): console=[$(tr '\n' ';' < "$stem.console" 2>/dev/null)]"
        return
    fi
    rm -rf "$WS/lock/wdir/$key"
    pass "$case_name"
}

case_a27_malformed_row_counts_alive() {
    # A ps data row with no WINPID column to read (a short or a
    # spaces-only row — malformed output, not evidence) is not
    # adjudicable: the read builtin assigns an empty string to the
    # remaining variables on such a row, and that empty string must
    # count as ALIVE, never fall into the winpid mismatch arm and read
    # as a death proof. The holder here is this very selftest shell
    # under its true live identity, so a takeover is a false kill; the
    # age cap stays disabled, so any takeover within the window is the
    # probe path firing on the malformed row alone.
    local dir="$WS/t27" key stem=a27 name=a27-malformed rc stub_dir holder_winpid
    mkdir -p "$dir"
    key=$(wdir_key_via_gate "$dir")
    key=${key%% *}
    read -r holder_winpid < /proc/self/winpid 2>/dev/null || holder_winpid=""
    make_wdir_lock "$key" \
"name=live-under-malformed-ps
pid=$$
winpid=$holder_winpid
started=$(date +%s)
dir=$PWD
cmd=this very selftest shell
path=$dir
"
    # The stub prints a header plus a data row of only three columns: a
    # row is present, but column 4 — WINPID — is not there to read.
    stub_dir="$WS/t27-stub"
    mkdir -p "$stub_dir"
    printf '#!/bin/sh\nprintf "PID PPID PGID WINPID TTY UID STIME COMMAND\\n1234 p g\\n"\n' > "$stub_dir/ps"
    chmod +x "$stub_dir/ps"
    PATH="$stub_dir:$PATH" NLANG_GATE_STALE_S=999999 \
        NLANG_GATE_WRITE_DIR=$dir timeout 12 bash "$GATE_SH" "$name" "$stem" \
        bash -c 'exit 0' > "$stem.console" 2>&1
    rc=$?
    if grep -F -q -- "taking over the write-directory lock on" "$stem.console"; then
        rm -rf "$WS/lock/wdir/$key"
        fail "$case_name" "live holder taken over on a malformed ps row (a row without a WINPID column is not a death proof): console=[$(tr '\n' ';' < "$stem.console" 2>/dev/null)]"
        return
    fi
    if [ "$rc" -ne 124 ]; then
        rm -rf "$WS/lock/wdir/$key"
        fail "$case_name" "leg exited rc=$rc (the 12s window must cut it off still waiting): console=[$(tr '\n' ';' < "$stem.console" 2>/dev/null)]"
        return
    fi
    rm -rf "$WS/lock/wdir/$key"
    pass "$case_name"
}

case_a16_env_vs_build_token() {
    # The addendum step-5 smoke (batch-C addendum 二.4): one leg's write
    # directory reaches gate.sh through the inline environment channel —
    # the spelling gate_tier's --gate-env declaration ships — and the
    # other's through a visible --build token in its command string, both
    # naming the same directory. The normalization has to fold the two
    # sources onto one key, so leg B's wait line names the directory leg
    # A's holder recorded. This is A5 with the channels swapped: here the
    # env channel holds first, which is the direction the assembly uses.
    local dir="$WS/t16"
    mkdir -p "$dir"
    local nameA=a16A nameB=a16B stemA=a16A stemB=a16B
    local ev="$WS/a16.events" goA goB records holder_path want
    goA=$(go_file "$case_name" A)
    goB=$(go_file "$case_name" B)
    leg_env "$nameA" "$stemA" "$goA" "$dir" bash "$SELF" --stub A "$ev" "$goA"
    if ! await "$ev" "start A"; then
        fail "$case_name" "leg A never started: events=[$(cat "$ev" 2>/dev/null)]"
        return
    fi
    if ! records=$(holder_records 1); then
        fail "$case_name" "no write-directory holder for the env-channel leg: holders=[$(holder_dump)]"
        return
    fi
    holder_path=${records##*$'\t'}
    leg "$nameB" "$stemB" "$goB" bash "$SELF" --stub B "$ev" "$goB" --build "$dir"
    want="LOCK $nameB: waiting for the write-directory lock on $holder_path ("
    if ! await "$stemB.console" "$want"; then
        fail "$case_name" "the argv-channel leg never waited for the env-channel holder's directory: console=[$(cat "$stemB.console" 2>/dev/null)] holders=[$(holder_dump)]"
        return
    fi
    release_leg "$goA"
    release_leg "$goB"
    if ! await "$ev" "finish B" || ! await "$stemA.console" "GATE $nameA: PASS" \
       || ! await "$stemB.console" "GATE $nameB: PASS"; then
        fail "$case_name" "a leg never finished: A=[$(cat "$stemA.console" 2>/dev/null)] B=[$(cat "$stemB.console" 2>/dev/null)]"
        return
    fi
    local want_events="start A
finish A
start B
finish B"
    if [ "$(cat "$ev" 2>/dev/null)" != "$want_events" ]; then
        fail "$case_name" "legs not serialized: events=[$(tr '\n' ';' < "$ev" 2>/dev/null)]"
        return
    fi
    pass "$case_name"
}

# The machine lock is gone (gate timing D-10, Task 12), so the leading
# --shared option is gone with it. An invocation that still names it has to
# fail loudly: silently eating the flag would let a stale caller run with its
# first token — the option — consumed and the real command starting one word
# late, which is a misparse no verdict line would explain. Rejecting every
# leading option the parser does not know is the general guard; --shared is
# just the option this removal makes stale.
case_a17_removed_option_rejected() {
    local stem=a17 rc
    bash "$GATE_SH" --shared "$stem" "$stem" bash -c 'exit 0' \
        > "$stem.out" 2> "$stem.err"
    rc=$?
    if [ "$rc" -ne 64 ]; then
        fail "$case_name" "a leading --shared should exit 64, got $rc: out=[$(tr '\n' ';' < "$stem.out" 2>/dev/null)]"
        return
    fi
    # The stderr must name the rejected option, not just print usage: a person
    # with a stale script has to see which word the parser refused.
    if [ "$(count_lines "$stem.err" "--shared")" -ne 1 ]; then
        fail "$case_name" "the rejection does not name --shared exactly once: err=[$(tr '\n' ';' < "$stem.err" 2>/dev/null)]"
    else
        pass "$case_name"
    fi
}

# The coordination variables belong to the gate instance that was handed
# them (gate timing R-100): gate.sh strips every inherited NLANG_GATE_*
# name at the single point where it dispatches the wrapped command, so a
# consumer that nests another gate behind a leg derives its claims from
# its own argv instead of from the outer batch's environment. The census
# probes dump one surviving NLANG_GATE_* name per line: the a-leg hands
# gate.sh five coordination variables through its process environment
# (the tier --gate-env channel), and both the wrapped command's census
# and the nested gate's own wrapped census must then come back empty,
# with the nested gate's lock line naming the directory its own --build
# token gave. The b-leg is the regression guard for the opposite side of
# that same line: a gate's own claim still resolves from its process
# environment (the leg_env channel, spec D-3), because the strip sits
# downstream of the claim step.
case_a18_nested_namespace_strip() {
    local inner="$WS/a18-inner" outer="$WS/a18-outer" norm
    mkdir -p "$inner" "$outer"
    local probe="$WS/a18-probe.sh" census="$WS/a18-census.sh"
    printf '%s\n' \
        '#!/bin/bash' \
        'compgen -e | grep "^NLANG_GATE_" > "$1" || true' \
        'bash "$2" a18nest "$3" bash "$6" "$5" --build "$4"' \
        > "$probe"
    printf '%s\n' \
        '#!/bin/bash' \
        'compgen -e | grep "^NLANG_GATE_" > "$1" || true' \
        > "$census"
    local c1="$WS/a18.c1" c2="$WS/a18.c2"
    env NLANG_GATE_MACHINE_SCALE=0.5 NLANG_GATE_TIER_WORK="$WS/a18-work" \
        NLANG_GATE_CMAKE="$WS/a18-cmake.bat" \
        NLANG_GATE_CTEST="$WS/a18-ctest.bat" \
        NLANG_GATE_SH="$WS/a18-candidate.sh" \
        bash "$GATE_SH" a18a a18a \
        bash "$probe" "$c1" "$GATE_SH" "$WS/a18nest" "$inner" "$c2" \
        "$census" > a18a.console 2>&1 &
    if ! await a18a.console "GATE a18a:"; then
        fail "$case_name" "the census leg never finished: console=[$(tr '\n' ';' < a18a.console 2>/dev/null)]"
        return
    fi
    if [ ! -f "$c1" ] || [ -s "$c1" ]; then
        fail "$case_name" "the wrapped command still sees inherited coordination variables: census1=[$(tr '\n' ';' < "$c1" 2>/dev/null)]"
        return
    fi
    norm=$(cygpath -ma "$inner" 2>/dev/null | tr 'A-Z' 'a-z')
    [ -n "$norm" ] || norm=$(realpath -m "$inner" 2>/dev/null)
    if ! grep -F -q "($norm)" a18a.out 2>/dev/null \
       || ! grep -F -q "GATE a18nest: PASS" a18a.out 2>/dev/null; then
        fail "$case_name" "the nested gate lost its own argv-derived lock: out=[$(tr '\n' ';' < a18a.out 2>/dev/null)]"
        return
    fi
    if [ ! -f "$c2" ] || [ -s "$c2" ]; then
        fail "$case_name" "the nested command still sees inherited coordination variables: census2=[$(tr '\n' ';' < "$c2" 2>/dev/null)]"
        return
    fi
    leg_env a18b a18b "" "$outer" bash -c "echo b-ran"
    if ! await a18b.console "GATE a18b: PASS" \
       || ! grep -F -q "write-directory lock acquired" a18b.console; then
        fail "$case_name" "the environment channel of a gate's own claim regressed: console=[$(tr '\n' ';' < a18b.console 2>/dev/null)]"
    else
        pass "$case_name"
    fi
}

# gate_tier.sh is the assembler: it works out which legs a change needs and hands
# each one to gate.sh. Two properties have to hold for a batch to mean anything,
# and neither is visible from inside gate.sh:
#   - every leg really reaches gate.sh. A leg whose command cannot even start has
#     to come out as a FAIL verdict, not as the "NO-VERDICT" placeholder the
#     verdict block prints for a leg that never wrote a log.
#   - the batch's exit code carries the legs' verdicts. A person scripting the
#     batch reads the exit code; one that stays 0 while every leg is red turns a
#     red batch green.
# One leg pins both, and it is the cheapest leg the assembler can build: T0 with a
# path the impact map does not know falls back to the full Debug unit family and
# schedules no e2e leg at all, and a build tree that does not exist fails that leg
# the moment the shell tries to enter it. The tier work directory is redirected
# into this workspace so the leg's logs cannot collide with a real batch's, and
# the legs inherit the private NLANG_GATE_LOCK_DIR exported above.
make_stub_doors() { # make_stub_doors <prefix> -- cmake/ctest stub doors in $WS
  local p="$1"
  cat > "$WS/$p-stub-cmake.py" <<'STUB'
import os, sys
a = sys.argv[1:]
b = a[a.index("-B") + 1]
os.makedirs(b, exist_ok=True)
flag = "OFF"
for t in a:
    if t.startswith("-DNLANG_PERF_TESTS="):
        flag = t.split("=", 1)[1]
with open(os.path.join(b, "perf.flag"), "w") as fh:
    fh.write(flag)
STUB
  cat > "$WS/$p-stub-ctest.py" <<'STUB'
import json
print(json.dumps({"tests": []}))
STUB
  # .bat doors because CreateProcess spawns no script; the interpreter
  # resolves through the tier's own resolver (gate_python.sh) and %~dp0
  # anchors beside the .bat.
  local door_py
  door_py=$(gate_python) || door_py=""
  printf '@echo off\r\n"%s" -I "%%~dp0%s-stub-cmake.py" %%*\r\n' "$door_py" "$1" > "$WS/$1-stub-cmake.bat"
  printf '@echo off\r\n"%s" -I "%%~dp0%s-stub-ctest.py" %%*\r\n' "$door_py" "$1" > "$WS/$1-stub-ctest.bat"
}

seed_fresh_stub_tree() { # seed_fresh_stub_tree <tree>
  # The cache seed plus every artifact class the freshness preflight
  # judges, all created now so their mtimes clear the real repo's
  # input sweep: a batch on this tree survives leg one and its own
  # red comes later (the uncalibrated unit leg). The stdlib copy is
  # recursive: the freshness rule judges every module the repo's
  # stdlib holds -- including the web package's sub-directory arm --
  # so the seed must mirror the whole directory shape, not just the
  # top-level *.n files.
  local tree="$1" t
  mkdir -p "$tree/src/tools/ncc/Debug" "$tree/src/tools/nvm/Debug" \
           "$tree/src/tools/ndb/Debug" "$tree/native/Debug" \
           "$tree/tests/Debug" "$tree/stdlib"
  printf 'CMAKE_GENERATOR:INTERNAL=Stub\n' > "$tree/CMakeCache.txt"
  for t in ncc nvm ndb; do
    : > "$tree/src/tools/$t/Debug/$t.exe"
  done
  : > "$tree/native/Debug/nlang_io.dll"
  : > "$tree/tests/Debug/test_stub.exe"
  cp -r "$REPO"/stdlib/. "$tree/stdlib/"
}

case_a10_gate_tier_batch() {
    if ! command -v cygpath > /dev/null 2>&1; then
        skip "$case_name" "no cygpath: the stub doors need Windows-form paths"
        return
    fi
    local out=a10-tier.out rc
    # T-perf-names (D-6) repeats the master tree's cache shape in two
    # scratch configures to learn the perf class, so this batch needs a
    # seed cache on disk, and its sampling passes through the cmake/ctest
    # door stubs (the same isolation the tier smoke pins). The unit leg's
    # failure is the uncalibrated path: the tree holds no suite to
    # sample. The ambient machine scale is dropped because a scale
    # inherited from a surrounding batch would skip that sampling and
    # leave bare ctest reporting an empty success on the cache-only tree.
    make_stub_doors a10
    seed_fresh_stub_tree "$WS/a10-tree"
    # The doors' consumers are Windows processes (gate_time_schedule.py's
    # subprocess.run): the value must be a Windows path or CreateProcess
    # resolves /tmp/... against the current drive, cmd prints its GBK
    # not-found text and the utf-8 capture dies mid-read.
    NLANG_GATE_TIER_WORK="$WS/a10" \
        NLANG_GATE_CMAKE="$(cygpath -w "$WS/a10-stub-cmake.bat")" \
        NLANG_GATE_CTEST="$(cygpath -w "$WS/a10-stub-ctest.bat")" \
        env -u NLANG_GATE_MACHINE_SCALE \
        bash "$TIER_SH" T0 --master-tree "$WS/a10-tree" \
        --paths src/__selftest_unmapped__.cpp > "$out" 2>&1
    rc=$?
    if ! grep -F -q -- "GATE T-preflight-fresh: PASS" "$out" 2>/dev/null; then
        fail "$case_name" "the preflight did not pass on the fresh stub tree (rc=$rc): [$(tr '\n' ';' < "$out" 2>/dev/null)]"
        return
    fi
    if ! grep -F -q -- "GATE T0-unit: FAIL" "$out" 2>/dev/null; then
        fail "$case_name" "the batch printed no FAIL verdict for its leg (rc=$rc): [$(tr '\n' ';' < "$out" 2>/dev/null)]"
        return
    fi
    if [ "$rc" -eq 0 ]; then
        fail "$case_name" "a batch with a failing leg exited 0: [$(tr '\n' ';' < "$out" 2>/dev/null)]"
        return
    fi
    pass "$case_name"
}

case_a19_preflight_red_aborts() {
    if ! command -v cygpath > /dev/null 2>&1; then
        skip "$case_name" "no cygpath: the stub doors need Windows-form paths"
        return
    fi
    #Finding 1 of the preflight review, round two: leg() used to
    #return the trailing echo's status (always 0), so the carried red
    #was dead code and the batch swept on past a red preflight. The
    #case must be non-vacuous: everything after leg one is viable
    #(stub doors, seed cache, fresh artifacts -- the a10 recipe), so
    #the only red is the one artifact deliberately touched stale
    #below, and any later leg line means the guard is dead again.
    local out=a19-preflight-abort.out rc
    make_stub_doors a19
    seed_fresh_stub_tree "$WS/a19-tree"
    touch -d 2020-01-01 "$WS/a19-tree/src/tools/ncc/Debug/ncc.exe"
    #Windows-form door paths: the same CreateProcess reason as a10.
    NLANG_GATE_TIER_WORK="$WS/a19" \
        NLANG_GATE_CMAKE="$(cygpath -w "$WS/a19-stub-cmake.bat")" \
        NLANG_GATE_CTEST="$(cygpath -w "$WS/a19-stub-ctest.bat")" \
        env -u NLANG_GATE_MACHINE_SCALE \
        bash "$TIER_SH" T0 --master-tree "$WS/a19-tree" \
        --paths src/__selftest_unmapped__.cpp > "$out" 2>&1
    rc=$?
    if ! grep -F -q -- "GATE T-preflight-fresh: FAIL" "$out" 2>/dev/null; then
        fail "$case_name" "the stale tool did not red the preflight (rc=$rc): [$(tr '\n' ';' < "$out" 2>/dev/null)]"
        return
    fi
    if grep -F -q -- "T0-unit" "$out" 2>/dev/null; then
        fail "$case_name" "the batch assembled legs after a red preflight (the carried red is dead again)"
        return
    fi
    if [ "$rc" -eq 0 ]; then
        fail "$case_name" "a batch aborted by the preflight exited 0"
        return
    fi
    pass "$case_name"
}

# T2-lite is the explicit operator choice for a merged release's close-out
# (user ruling 2026-11-26): the Debug unit suite runs with the exclusion
# union OFF -- a close-out carries its own slow and samples members (the
# D-20 roster) -- and the faces the ruling skips (IDE-tree ctest, ASan
# units, plain-Debug e2e, the perf class, the carrier pairing) must be
# absent from the assembly, not merely unexecuted. The preflight still
# comes first and judges exactly the two Debug suites lite consumes; the
# Release config is built inside the batch, so judging it at leg one
# would red on artifacts the batch itself produces. The dry run turns
# each property into a string comparison. The a10 recipe (stub doors +
# seed cache) is needed even here: perf_names is a producer, not a leg,
# so --dry-run does not stop it from configuring and enumerating its
# scratch trees. The stub enumeration is empty, so a correct unit leg
# carries no -E at all -- but an exclusion union silently turned on
# would read the real reference table and show one, and the samples
# members it must not hold are the close-out members themselves.
case_a20_t2_lite_assembly() {
    if ! command -v cygpath > /dev/null 2>&1; then
        skip "$case_name" "no cygpath: the stub doors need Windows-form paths"
        return
    fi
    local out=a20-t2-lite.out rc first release_specs ctest_trees verdict_head
    local legs unit_e
    make_stub_doors a20
    seed_fresh_stub_tree "$WS/a20-tree"
    #Windows-form door paths (a10's reason): --dry-run does not stop
    #perf_names from running the doors through Windows Python.
    NLANG_GATE_TIER_WORK="$WS/a20" \
        NLANG_GATE_CMAKE="$(cygpath -w "$WS/a20-stub-cmake.bat")" \
        NLANG_GATE_CTEST="$(cygpath -w "$WS/a20-stub-ctest.bat")" \
    env -u NLANG_GATE_MACHINE_SCALE \
    bash "$TIER_SH" T2-lite --dry-run \
        --master-tree "$WS/a20-tree" --asan-tree "$WS/a20-tree" \
        --ide-tree "$WS/a20-tree" > "$out" 2>&1
    rc=$?
    first=$(sed -n 's/^LEG \([T0-9a-z-]*\):.*/\1/p' "$out" | head -1)
    release_specs=$(grep -o -- ':Release' "$out" | wc -l)
    ctest_trees=$(grep -o -- '--ctest-tree ' "$out" | wc -l)
    verdict_head=$(grep -c -- '===== T2-lite verdicts =====' "$out")
    legs=$(sed -n 's/^LEG \([T0-9a-z-]*\):.*/\1/p' "$out" \
        | tr '\n' ' ' | sed 's/[ ]*$//')
    if [ "$rc" -ne 0 ] || [ "$first" != "T-preflight-fresh" ]; then
        fail "$case_name" "lite's first leg is not the preflight (rc=$rc): [$first]"
        return
    fi
    if [ "$release_specs" -ne 0 ]; then
        fail "$case_name" "the preflight judged a Release config the batch builds itself: $release_specs"
        return
    fi
    if [ "$ctest_trees" -ne 2 ] || [ "$verdict_head" -ne 1 ]; then
        fail "$case_name" "expected two judged Debug trees and one lite verdict header, got $ctest_trees/$verdict_head"
        return
    fi
    if [ "$legs" != \
        "T-preflight-fresh T2-lite-debug-unit T2-lite-debug-unit-budget T2-lite-debug-unit-timeouts T2-asan-e2e-full T2-release-build T2-release-e2e T-guards-complete T-guards-orphans T-schedule T-docs-pytest T-docs-build-en T-docs-build-zh T-docs-check-en T-docs-check-zh" ]; then
        fail "$case_name" "the lite leg list is not the ruled assembly: [$legs]"
        return
    fi
    # A samples member in the unit leg's -E would mean the exclusion
    # union silently turned on and the close-out dropped its own
    # members. Under the stub doors the correct leg carries no -E at
    # all, which is exactly what the close-out owes with no perf names
    # to subtract.
    unit_e=$(sed -n "s/^LEG T2-lite-debug-unit:.* -E '\([^']*\)'.*/\1/p" "$out")
    case "$unit_e" in
      *mnist_mlp*)
        fail "$case_name" "the lite unit leg excludes close-out members: -E [$unit_e]"
        return
        ;;
    esac
    pass "$case_name"
}

# The docs checker walks the cross-language links (en pages point at
# ../../zh/index.html and the reverse), so a language whose sibling site has
# not been built yet reports that sibling's home page as a missing target. The
# assembler therefore builds en and zh before checking either — an order
# property the legs themselves cannot defend, since each leg only sees its own
# site directory. The per-language build-then-check order passed for months
# because an earlier run had left the sibling site on disk, so nothing but the
# leg sequence pins it. A dry run prints the planned legs without executing
# them, which makes the check a string comparison instead of four docs builds.
case_a11_docs_leg_order() {
    local out=a11-docs-order.out rc order
    NLANG_GATE_TIER_WORK="$WS/a11" bash "$TIER_SH" T1 --docs --dry-run \
        --master-tree "$WS/no-such-tree" --asan-tree "$WS/no-such-tree" \
        --ide-tree "$WS/no-such-tree" > "$out" 2>&1
    rc=$?
    order=$(sed -n 's/^LEG \(T-docs-[a-z-]*\):.*/\1/p' "$out" \
        | tr '\n' ' ' | sed 's/[ ]*$//')
    if [ "$order" != \
        "T-docs-pytest T-docs-build-en T-docs-build-zh T-docs-check-en T-docs-check-zh" ]; then
        fail "$case_name" "docs legs are not both builds before both checks (rc=$rc): [$order]"
        return
    fi
    pass "$case_name"
}

case_a12_docs_site_dir_absolute() {
    # mkdocs resolves --site-dir against the config file's directory, not the
    # caller's, so a relative NLANG_GATE_TIER_WORK once built one site and
    # checked another: the check leg reported zero pages and 112 nav coverage
    # violations for a batch whose content was fine. The assembler therefore has
    # to absolutize the work directory before any leg prints it.
    local out=a12-site-dir.out rc seen bad
    NLANG_GATE_TIER_WORK=rel-tier bash "$TIER_SH" T1 --docs --dry-run \
        --master-tree "$WS/no-such-tree" --asan-tree "$WS/no-such-tree" \
        --ide-tree "$WS/no-such-tree" > "$out" 2>&1
    rc=$?
    seen=$(sed -n 's/.* --site-dir \([^ ]*\).*/\1/p' "$out" | wc -l)
    bad=$(sed -n 's/.* --site-dir \([^ ]*\).*/\1/p' "$out" \
        | grep -v -E '^(/|[A-Za-z]:[\\/])' | tr '\n' ' ')
    if [ "$seen" -ne 4 ]; then
        fail "$case_name" "expected 4 --site-dir arguments in the docs legs (rc=$rc): got $seen"
        return
    fi
    if [ -n "$bad" ] || [ "$rc" -ne 0 ]; then
        fail "$case_name" "a relative work dir leaked a relative --site-dir (rc=$rc): [$bad]"
        return
    fi
    pass "$case_name"
}

# The freshness preflight must be the first leg of every tier assembly:
# staleness discovered at leg one costs a rebuild, the same discovery at
# leg fourteen costs the batch. The tier maps also differ on purpose --
# T1 judges the master tree's Release tools (the docs legs consume what
# no leg builds), while T2 excludes them because T2-release-build
# produces that config inside the batch before anything consumes it. A
# dry run turns both properties into string comparisons.
case_a18_preflight_first_leg() {
    local out=a18-preflight.out rc first t1_release t2_release
    #The tier script prints tree flags in the Windows forward-slash spelling
    #(cygpath -m of what it was given), not the POSIX form $WS carries.
    #Without cygpath (POSIX host) the tier prints the POSIX spelling as-is,
    #so the expected text simply is $WS.
    local ws_win
    if command -v cygpath > /dev/null 2>&1; then
        ws_win=$(cygpath -m "$WS")
    else
        ws_win="$WS"
    fi
    NLANG_GATE_TIER_WORK="$WS/a18" bash "$TIER_SH" T1 --docs --dry-run \
        --master-tree "$WS/no-such-tree" --asan-tree "$WS/no-such-tree" \
        --ide-tree "$WS/no-such-tree" > "$out" 2>&1
    rc=$?
    first=$(sed -n 's/^LEG \([T0-9a-z-]*\):.*/\1/p' "$out" | head -1)
    t1_release=$(grep -c -- "--tree $ws_win/no-such-tree:Release" "$out")
    if [ "$first" != "T-preflight-fresh" ] || [ "$rc" -ne 0 ]; then
        fail "$case_name" "T1's first leg is not the preflight (rc=$rc): [$first]"
        return
    fi
    if [ "$t1_release" -ne 1 ]; then
        fail "$case_name" "T1's preflight does not judge the master Release tools"
        return
    fi
    NLANG_GATE_TIER_WORK="$WS/a18" bash "$TIER_SH" T2 --dry-run \
        --master-tree "$WS/no-such-tree" --asan-tree "$WS/no-such-tree" \
        --ide-tree "$WS/no-such-tree" > "$out" 2>&1
    rc=$?
    first=$(sed -n 's/^LEG \([T0-9a-z-]*\):.*/\1/p' "$out" | head -1)
    t2_release=$(grep -c -- "--tree $ws_win/no-such-tree:Release" "$out")
    if [ "$first" != "T-preflight-fresh" ] || [ "$rc" -ne 0 ]; then
        fail "$case_name" "T2's first leg is not the preflight (rc=$rc): [$first]"
        return
    fi
    if [ "$t2_release" -ne 0 ]; then
        fail "$case_name" "T2's preflight judges the Release config its own batch builds"
        return
    fi
    NLANG_GATE_TIER_WORK="$WS/a18" bash "$TIER_SH" T0 --dry-run \
        --master-tree "$WS/no-such-tree" --paths src/__selftest_unmapped__.cpp \
        > "$out" 2>&1
    rc=$?
    first=$(sed -n 's/^LEG \([T0-9a-z-]*\):.*/\1/p' "$out" | head -1)
    if [ "$first" != "T-preflight-fresh" ] || [ "$rc" -ne 0 ]; then
        fail "$case_name" "T0's first leg is not the preflight (rc=$rc): [$first]"
        return
    fi
    pass "$case_name"
}

run_case() { # run_case <name> <function>: no case runs once the budget is gone
    local case_name="$1"   # visible to the case body through bash's dynamic scope
    if [ "$(deadline)" -eq 0 ]; then
        fail "$1" "sentinel deadline already passed"
        return
    fi
    "$2"
}

# --- driver -----------------------------------------------------------------

run_case a1-same-tree-spellings case_a1_same_tree_spellings
run_case a2-same-tree-case case_a2_same_tree_case
run_case a3-different-trees case_a3_different_trees
run_case a4-two-tree-vs-single case_a4_two_tree_vs_single
run_case a5-env-write-dir case_a5_env_write_dir
run_case a6-no-write-dir case_a6_no_write_dir
run_case a7-print-write-dirs case_a7_print_write_dirs
run_case a8-usage-lists-print-mode case_a8_usage_lists_print_mode
run_case a9-no-digest-warning case_a9_no_digest_warning
# A13-A16 pin the claim lock and the two-channel write-directory smoke on
# gate.sh itself, so they sit with the other locking cases, before the
# assembler cases (spec 八.3 run-order rule).
run_case a13-claim-serialize case_a13_claim_serialize
run_case a14-claim-distinct-resources case_a14_claim_distinct_resources
run_case a15-claim-stale-takeover case_a15_claim_stale_takeover
run_case a16-env-vs-build-token case_a16_env_vs_build_token
run_case a17-removed-option-rejected case_a17_removed_option_rejected
run_case a18-nested-namespace-strip case_a18_nested_namespace_strip
# A21-A27 pin the holder-liveness probe (the 2026-12-06 power-loss
# incident) on gate.sh itself, so they sit with the other locking cases,
# before the assembler cases (spec 八.3 run-order rule): dead holders
# must be taken over without waiting out LOCK_STALE_S, live holders must
# never be stolen, reused pids count as dead, the boot proof outranks a
# convincing live identity, unadjudicable remnants stay with the age
# cap, a failed probe counts as alive, and so does a malformed ps row
# — one with no WINPID column to read.
run_case a21-dead-holder-taken-over case_a21_dead_holder_taken_over
run_case a22-live-holder-not-stolen case_a22_live_holder_not_stolen
run_case a23-reused-pid-taken-over case_a23_reused_pid_taken_over
run_case a24-boot-proof-overrides-identity case_a24_boot_proof_overrides_identity
run_case a25-legacy-holder-no-winpid-waits case_a25_legacy_holder_no_winpid_waits
run_case a26-probe-failure-counts-alive case_a26_probe_failure_counts_alive
run_case a27-malformed-row-counts-alive case_a27_malformed_row_counts_alive
# A10 drives the batch assembler rather than gate.sh itself, so it comes after the
# locking cases, which own the run order spec 八.3 fixes for gate.sh.
run_case a10-gate-tier-batch case_a10_gate_tier_batch
run_case a11-docs-leg-order case_a11_docs_leg_order
run_case a12-docs-site-dir-absolute case_a12_docs_site_dir_absolute
run_case a18-preflight-first-leg case_a18_preflight_first_leg
run_case a19-preflight-red-aborts case_a19_preflight_red_aborts
run_case a20-t2-lite-assembly case_a20_t2_lite_assembly

verdict() {
    if [ "$failures" -eq 0 ]; then
        echo "SELFTEST: PASS"
    else
        echo "SELFTEST: FAIL n=$failures"
    fi
    exit "$failures"
}

verdict
