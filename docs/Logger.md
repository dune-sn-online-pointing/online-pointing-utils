<!-- modified using Claude Code with Claude Opus 4.8 by H. Schellman on 2026-11-20 at 16:04:20 UTC -->

# Logger (simple-cpp-logger) — fragility note & TODO

**Status:** open / investigate later
**Submodule:** `submodules/simple-cpp-logger` — https://github.com/nadrino/simple-cpp-logger.git
**Pinned version at time of writing:** `3.1.0-22-ga47adff` (commit `a47adff5c3098f6e9a98017e27e1e339b0dd1af9`)
**We do not own this submodule.** Do not patch it locally for now — this file is a
reminder to revisit and to raise the issue upstream with the author (nadrino).

---

## Symptom

```
./scripts/sequence.sh -bt -d -j json/local_es_bg.json
```
segfaults during `backtrack_tpstream`, right after the debug line:

```
[Backtracking.cpp]:  Looking for event number 102 in tree with mcparticles entries
```

- Happens **only with `-d`** (debug logging). Without `-d` the identical binary on the
  identical input runs to completion and writes correct output.
- The crashing binary (`build/src/app/backtrack_tpstream`) predates the
  `TriggerPrimitive -> BTTriggerPrimitive` rename and links only
  `backtrackingLibs clustersLibs` (never `inputsLibs`), so the rename is **not** the cause.

## Backtrace (lldb)

```
#0  _platform_memmove                               ← writes to an ASCII "address"
#2  fwrite
#3  std::__stdoutbuf<char>::overflow
#4..#10 LoggerUtils::StreamBufferSupervisor::overflow(int)   ← apparent chain
#15 Logger::operator<<<char [14]>                   ← logging the literal "found  event "
#16 get_first_and_last_event(...)                   ← src/backtracking/Backtracking.cpp:619 (debug-only LogInfo)
#17 read_tpstream(...)
#18 main
```

Faulting address `0x746e61656772616c` is **ASCII text, not a pointer** — the classic
signature of a `std::streambuf*` that has been overwritten with string character data.

## Root cause (so far)

**The logger is the victim, not the culprit.**

1. Something writes past a buffer during the event-102 `-d` path and clobbers the
   logger's downstream `streambuf` pointer with string bytes. The next debug line
   flushes through that pointer → `memmove` on an ASCII address → crash.
2. The overflowed buffer is almost certainly **ROOT-owned memory** (TTree / `std::string`
   branch buffers). Evidence: an AddressSanitizer build (`-fsanitize=address`) of
   `backtrack_tpstream` run with `-d` **does not reproduce** the crash and reports no
   `heap-buffer-overflow` — because ASan cannot put redzones on ROOT's (uninstrumented)
   allocations, and shifting the heap layout moves the stray write off the logger pointer.
   This confirms layout-dependent memory corruption.
3. The "7-deep `overflow`" frames above are therefore corrupted-pointer unwinding, not
   seven real supervisors — under C++20 there is a single supervisor instance.

Why it "worked early yesterday" with the same binary: the corruption is
heap-layout-dependent and the input is a freshly regenerated 5.4 GB file (now a symlink
into `newsnb`), so allocation patterns changed and the stray write now lands on the
logger pointer.

## Why the logger design makes this fatal (the part to raise upstream)

In `submodules/simple-cpp-logger/include/implementation/LoggerUtils.h`
(`class StreamBufferSupervisor`) and `.../Logger.h`:

1. **Global `std::cout` hijack.** The supervisor installs itself as `std::cout`'s
   `rdbuf` (ctor: `_outputStream_->rdbuf(this)`) and forwards byte-by-byte to the saved
   real buffer via `overflow()`. Any corruption of the saved pointer — by *any* code in
   the process — becomes a hard crash inside logging, far from the real cause.
2. **Dead static object that also hijacks cout at static-init time.**
   `static ... StreamBufferSupervisor _streamBufferSupervisor_;` (Logger.h ~line 205,
   with pre-C++17 copies ~233/274) is **never used** — all code goes through the heap
   pointer `_streamBufferSupervisorPtr_`. But its constructor still grabs and replaces
   `std::cout`'s `rdbuf` during static initialisation (a `std::cout`
   static-initialisation-order hazard) and adds a redundant link to the chain.

(The logger's own formatting is fine: `formatString` uses a correctly-sized `snprintf`
heap buffer, so it is not the overflow source.)

## Suggested fix (upstream, for reference — NOT applied here)

1. **Delete the unused static `_streamBufferSupervisor_`** (all three decls/defs). Leaves
   exactly one supervisor wrapping cout and removes the static-init-order hijack.
2. **Stop hijacking global `std::cout`.** Give the supervisor its own private
   `std::ostream` bound to itself, capture `std::cout.rdbuf()` once as the downstream
   sink, and never call `std::cout.rdbuf(this)`. Logging still sees every byte (for the
   `\r`/`\n` last-char tracking) and still reaches the terminal, but global `std::cout`
   is left untouched, so unrelated corruption can no longer crash logging.

```cpp
StreamBufferSupervisor(){
    _streamBufferPtr_ = std::cout.rdbuf();   // capture real sink ONCE
    setp(nullptr, nullptr);
    // do NOT call std::cout.rdbuf(this);
}
~StreamBufferSupervisor() override {
    if (_outFileStream_.is_open()) _outFileStream_.close();
    // nothing to restore — cout's buffer was never replaced
}
int_type overflow(int_type c) override {
    if (_streamBufferPtr_ != nullptr && _streamBufferPtr_ != this)  // self-guard
        _streamBufferPtr_->sputc(char(c));
    _lastChar_ = char(c);
    return c;
}
private:
    std::ostream  _loggerStream_{this};
    std::ostream* _outputStream_ = &_loggerStream_;   // was &std::cout
```

## The real cure (our side) — strong candidate identified

Logger hardening only stops this from being *fatal*. The underlying corruption lives in
our code, not the submodule. The most likely root cause (consistent with all evidence):

**A cached TTree retains stale `std::string*` branch addresses across events.**

In `src/backtracking/Backtracking.cpp`, `read_tpstream` is called once per event and the
input file is opened once and reused (`if (file->GetName() != filename)`, line ~143).
`file->Get(".../mcparticles")` therefore returns the **same cached TTree object** on
every event (line ~304). The string branches are bound like:

```cpp
std::string* generator_name = new std::string();   // line ~326, stack-local pointer, leaked
std::string* process        = new std::string();   // line ~338
MCparticlestree->SetBranchAddress("generator_name", &generator_name);  // line ~340
MCparticlestree->SetBranchAddress("process",        &process);
```

`&generator_name` / `&process` are the addresses of **stack-local** pointer variables.
When `read_tpstream` returns, those stack slots die, but the cached tree still holds
them. On the *next* event, `get_first_and_last_event` (line ~318) calls `GetEntry` on
that same tree with only `"event"` rebound (line ~316) — so ROOT writes the string
branches **through the now-dead stack addresses** → memory corruption. The ASCII
faulting address is a `std::string`'s inline (SSO) bytes being interpreted as a
destination pointer.

This matches the observed pattern exactly:
- **Event 101 is fine** — first fetch of the tree; during its scan the string branches
  have no user address, so `GetEntry` reads them into ROOT's own buffer (safe).
- **Event 102 crashes** — the tree is reused and its string branches now point into
  event 101's dead `read_tpstream` stack frame.
- Heisenbug under ASan — the shifted stack/heap layout moves the stray write off the
  logger pointer.

### Candidate fixes (choose one), in `read_tpstream`:
- Call `MCparticlestree->ResetBranchAddresses();` (and the same for mctruth/simides
  trees) **before** `get_first_and_last_event`, so the scan's `GetEntry` can't touch the
  stale string branches; or
- `SetBranchStatus("*", 0)` then enable only `"event"` for the scan; or
- Make the `std::string` objects and their branch bindings **persistent** (static or a
  member kept alive across events) rather than per-call stack locals, and rebind every
  branch before each `GetEntry`.

(Previously suspected "buffer too small" — ruled out: ROOT owns and resizes the
`std::string`, so enlarging/`reserve()`-ing it does not change the faulting write.)

## Action items

- [ ] File an issue on https://github.com/nadrino/simple-cpp-logger describing the
      global-`std::cout`-hijack fragility and the unused static supervisor (reference
      version `3.1.0-22-ga47adff`).
- [ ] Fix the stale-branch-address corruption in `read_tpstream` (see "real cure"
      above): reset/disable the cached tree's string branches before the per-event scan,
      or persist the `std::string` objects and their bindings.
- [ ] Workaround until then: run the `-bt` step without `-d`, which completes normally.
