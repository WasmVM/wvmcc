#!/bin/sh
# #315: compare the code wvmcc generates with the AST passes (the default) and
# without them (-O0), over every source the tests/standard suite compiles.
#
# Usage: scripts/compare-instr-count.sh <build-dir> [<ctest -R regex>]
#
# The compile commands are taken from ctest itself (`ctest -N -V -L standard`),
# so each source is compiled with exactly the flags its test uses. Each command
# is run twice with -v added, once more with -O0, and the `stats: total` line
# (#309) of each run is compared. Output files go to a temporary directory;
# the suite's own outputs are not touched. Tests that run a wrapper rather than
# wvmcc are skipped; a test that runs wvmcc and then wasmvm is compiled only.
#
# Prints one tab-separated line per test:
#   name  O0-instrs  default-instrs  O0-bytes  default-bytes  status
# and a summary. Exits 1 if the default build of any source has more
# instructions than its -O0 build, or if a source compiles in one mode but not
# the other; 2 on a usage or setup error.
#
# The build must have the passes on by default: a build configured with
# WVMCC_DEFAULT_OPT_LEVEL=O0 compiles without them either way, so the
# comparison would always come out equal. Such a build is refused.

set -u

if [ $# -lt 1 ] || [ $# -gt 2 ]; then
    echo "usage: $0 <build-dir> [<ctest -R regex>]" >&2
    exit 2
fi
build=$1
filter=${2-}
if [ ! -d "$build" ]; then
    echo "error: $build is not a directory" >&2
    exit 2
fi
build=$(cd "$build" && pwd)   # absolute: the compiles run in a temporary directory
wvmcc="$build/wvmcc"
if [ ! -x "$wvmcc" ]; then
    echo "error: $wvmcc not found or not executable" >&2
    exit 2
fi
if grep -q '^WVMCC_DEFAULT_OPT_LEVEL:STRING=O0$' "$build/CMakeCache.txt" 2>/dev/null; then
    echo "error: $build was configured with WVMCC_DEFAULT_OPT_LEVEL=O0; its wvmcc never runs the passes" >&2
    exit 2
fi

tmp=$(mktemp -d) || exit 2
trap 'rm -rf "$tmp"' EXIT INT TERM

# name<TAB>command for each standard test.
if [ -n "$filter" ]; then
    ctest --test-dir "$build" -N -V -L standard -R "$filter" >"$tmp/list" 2>&1
else
    ctest --test-dir "$build" -N -V -L standard >"$tmp/list" 2>&1
fi
awk '
    /^[0-9]+: Test command: / {
        n = $1; sub(/:$/, "", n)
        c = $0; sub(/^[0-9]+: Test command: /, "", c)
        cmd[n] = c
        next
    }
    /^ *Test +#[0-9]+: / {
        n = $0; sub(/^ *Test +#/, "", n); sub(/:.*/, "", n)
        name = $0; sub(/^ *Test +#[0-9]+: /, "", name)
        if (n in cmd) print name "\t" cmd[n]
    }
' "$tmp/list" >"$tmp/tests"
if [ ! -s "$tmp/tests" ]; then
    echo "error: ctest listed no standard tests in $build" >&2
    exit 2
fi

# Runs the wvmcc command whose arguments are "$@" (without the executable),
# with -v and, if $mode is O0, -O0; any -o is redirected into $tmp. Sets
# rc, instrs and bytes.
run_mode() {
    mode=$1; shift
    out="$tmp/out.$mode"
    rm -f "$out"
    set -- "$@" -o "$out"   # a later -o wins over the test's own
    if [ "$mode" = O0 ]; then set -- -O0 "$@"; fi
    (cd "$tmp" && "$wvmcc" -v "$@") >"$tmp/log.$mode" 2>&1
    rc=$?
    line=$(grep '^stats: total: ' "$tmp/log.$mode" | tail -n 1)
    instrs=$(printf '%s\n' "$line" | sed -n 's/.* \([0-9][0-9]*\) instrs.*/\1/p')
    bytes=$(printf '%s\n' "$line" | sed -n 's/.* \([0-9][0-9]*\) bytes$/\1/p')
}

ntests=0; ncompared=0; nskipped=0; nfailed=0; nworse=0; nbetter=0
tot_o0=0; tot_def=0; tot_o0b=0; tot_defb=0
tab=$(printf '\t')

while IFS="$tab" read -r name cmd; do
    ntests=$((ntests + 1))
    # The wvmcc invocation: either the test command itself, or the part
    # before ` && ` of a `cmake -E env sh -c "<wvmcc ...> && <wasmvm ...>"`.
    eval "set -- $cmd"
    exe=$1
    case $exe in
        */wvmcc) shift ;;
        *)
            script=""
            for a in "$@"; do script=$a; done   # the sh -c argument is last
            case $script in
                *wvmcc\ *) ;;
                *) nskipped=$((nskipped + 1)); printf '%s\t-\t-\t-\t-\tskipped (not a wvmcc command)\n' "$name"; continue ;;
            esac
            first=${script%% && *}
            eval "set -- $first"
            case $1 in
                */wvmcc) shift ;;
                *) nskipped=$((nskipped + 1)); printf '%s\t-\t-\t-\t-\tskipped (not a wvmcc command)\n' "$name"; continue ;;
            esac
            ;;
    esac

    run_mode O0 "$@"; rc0=$rc; i0=$instrs; b0=$bytes
    run_mode def "$@"; rcd=$rc; id=$instrs; bd=$bytes

    if [ "$rc0" -ne 0 ] && [ "$rcd" -ne 0 ]; then
        nskipped=$((nskipped + 1))
        printf '%s\t-\t-\t-\t-\tskipped (does not compile in either mode)\n' "$name"
        continue
    fi
    if [ "$rc0" -ne 0 ] || [ "$rcd" -ne 0 ]; then
        nfailed=$((nfailed + 1))
        printf '%s\t-\t-\t-\t-\tFAIL: compiles with exit %s at -O0, %s by default\n' "$name" "$rc0" "$rcd"
        continue
    fi
    if [ -z "$i0" ] || [ -z "$id" ]; then
        nfailed=$((nfailed + 1))
        printf '%s\t-\t-\t-\t-\tFAIL: no stats line from -v\n' "$name"
        continue
    fi
    ncompared=$((ncompared + 1))
    tot_o0=$((tot_o0 + i0)); tot_def=$((tot_def + id))
    tot_o0b=$((tot_o0b + ${b0:-0})); tot_defb=$((tot_defb + ${bd:-0}))
    status=equal
    if [ "$id" -gt "$i0" ]; then status="FAIL: more instructions"; nworse=$((nworse + 1))
    elif [ "$id" -lt "$i0" ]; then status=fewer; nbetter=$((nbetter + 1)); fi
    printf '%s\t%s\t%s\t%s\t%s\t%s\n' "$name" "$i0" "$id" "${b0:--}" "${bd:--}" "$status"
done <"$tmp/tests"

echo
echo "tests: $ntests, compared: $ncompared, skipped: $nskipped, failed: $nfailed"
echo "instructions: -O0 $tot_o0, default $tot_def"
echo "bytes: -O0 $tot_o0b, default $tot_defb"
echo "sources with fewer instructions by default: $nbetter, with more: $nworse"
if [ "$ncompared" -eq 0 ]; then
    echo "error: nothing was compared" >&2
    exit 2
fi
if [ "$nworse" -ne 0 ] || [ "$nfailed" -ne 0 ]; then exit 1; fi
exit 0
