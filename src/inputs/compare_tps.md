<!-- modified using Claude Code with Claude Opus 4.8 by H. Schellman on 2026-11-16 at 03:57:21 UTC -->
<!-- modified using Claude Code with Claude Opus 4.8 by H. Schellman on 2026-11-18 at 21:10:36 UTC -->

# Compiling and running `compare_tps.C`

Three things have to be true: ROOT is available, you're in `src/inputs` (so the
`#include`s resolve), and the two env vars are set.

```bash
# 1. ROOT on PATH (once per terminal) — you're likely already in (cltest):
source scripts/init.sh                    # or: conda activate cltest

# 2. point at the two files:
export NEWTPS=/Users/claudette/Claude/online-pointing-utils/prodmarley_..._f0_tpstream_tps.root
export OLDTPS=/Users/claudette/mysnb/data/es/output/sig/prodmarley_..._f0_s0_l1_tps.root

# 3. compile + run:
cd src/inputs
root -l -b -q 'compare_tps.C+'
```

## Decoding `root -l -b -q 'compare_tps.C+'`

- `-l` no startup banner, `-b` batch (no graphics window), `-q` quit when done
- the **`+`** is ACLiC — "compile this with the real compiler" (not the
  interpreter); that's what makes the reader classes link
- the **single quotes** protect the `+` and later the `()` from the shell
- it must be run **from `src/inputs`** because the macro does
  `#include "oldtps.cxx"` — ACLiC looks in the macro's own directory

## Interactive equivalent

If you'd rather poke at it:

```
root -l
root [0] .L compare_tps.C+      // compile
root [1] compare_tps()           // run
root [2] .q                      // quit
```

First run compiles (makes a `compare_tps_C.so` / `.d` / `.pcm` next to the
macro); later runs are instant unless you edit it.

---

# `compare_tps_bychannel.C` — detailed channel-by-channel report

Same idea as `compare_tps.C`, but organized **by channel** and much more
detailed. For every channel that has a discrepancy it dumps **all** fields,
old vs new, in aligned columns, flagging the differing rows with `<<< DIFF`.
The full report goes to a **text file** (so you can grep/dig in it); only the
summary and the output path print to the terminal.

```bash
# ROOT on PATH, point at the two files (same as above), then:
export OLDRUN=1843               # optional — see "run" note below
export CMPOUT=compare_bychannel.txt   # optional — this is the default
cd src/inputs
root -l -b -q 'compare_tps_bychannel.C+'
```

## What it does

- **Matches** TPs by `(run, event, time_start)` within each channel — not by
  row order (channels aren't ordered the same way in the two files) and not by
  event alone (event numbers repeat across runs).
- **Skips** entries present on only one side (`OLD only` / `NEW only`) — they're
  still **counted** in the summary, just not printed.
- For each **discrepant** TP, writes a full old-vs-new block:

  ```
  channel 9:
      run 1843 event 105 time_start 45664:
        version                 old=2                 new=2
        ...
        particle_pdg            old=0                 new=11                   <<< DIFF
        generator_name          old='UNKNOWN'         new='largeant'           <<< DIFF
        particle_energy         old=0                 new=0.03449              <<< DIFF
        ...
  ```

  Every field is shown (so you can see what *agrees* as well as what differs);
  `<<< DIFF` marks the mismatches. Integer fields compared exactly; floating
  fields with a relative tolerance (old is `Float_t`, new is `Double_t`).

## Environment variables

- `NEWTPS`, `OLDTPS` — the two `_tps.root` files (required).
- `OLDRUN` — the run number for the OLD file. The old tps format has **no
  `run` branch**, so the old side is given one run: `$OLDRUN` if set, else the
  sole run found in the NEW file. If NEW has several runs and `$OLDRUN` is
  unset, the macro stops and asks you to set it.
- `CMPOUT` — output text file name (default `compare_bychannel.txt`, written in
  the current directory).

## Digging in the output

```bash
grep -c "<<< DIFF" compare_bychannel.txt            # total differing fields
grep "generator_name" compare_bychannel.txt | sort | uniq -c
sed -n '/^channel 9:/,/^channel /p' compare_bychannel.txt   # one channel's block
```
