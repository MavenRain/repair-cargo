# repair-cargo

Measure whether one exact Rust test detects changes to a named function.
Inspect a plan, then run the control and each mutant twice on private
copies of one Git snapshot. The report uses `repair-mutation-v1`, so
[repair-witness](https://github.com/MavenRain/repair-witness) can analyze
comparison survivors.

## Preview first

Build [repair-lang](https://github.com/MavenRain/repair-lang) first.
From a fresh Git clone of this repository, preview the included fixture.

```sh
make
build/repair-cargo --plan --staged . --workspace test/workspace --package batch-gate --lib --test tests::boundaries --file test/workspace/gate/src/lib.rs --def allows
```

The preview reads Git objects and prints the snapshot, lockfile digest,
target, exact test, Cargo arguments, source hash, replacement sites and
trial count. It runs no Cargo command. Use `--head REPO` for committed
files or `--staged REPO` for the complete stage-zero index. Both require
the Git root. File paths and the optional workspace directory are relative
to that root. A staged run checks all selected sites in the indexed file,
including unchanged lines. Narrow them using `--at`.

## Run a trusted test

Review the checkout, build scripts, dependencies, compiler configuration,
toolchain and test first. **Only use `--trusted` for code you trust to run
with your local privileges.** A disposable checkout isolates ordinary file
changes. Code can still access the host, credentials, network and external
paths. Cargo runs with `--offline --frozen` and needs dependencies and a
toolchain already available locally. Those flags govern Cargo resolution.
They provide no sandbox for subprocesses or toolchain managers.

```sh
build/repair-cargo --trusted --staged . --workspace test/workspace --package batch-gate --lib --test tests::boundaries --file test/workspace/gate/src/lib.rs --def allows --expect-plan PLAN_HASH --report build/report.json --evidence build/run.lang
```

Replace `PLAN_HASH` with the complete `sha256:...` value from the preview's
`plan` field. This optional check binds the Git snapshot, arguments and
mutation plan. An index change anywhere in the repository invalidates a
staged preview. It does not pin local caches, compiler binary contents or
ambient configuration. Use the normal native build plan and tests first.

- Select exactly one package and `--lib`, `--bin NAME` or
  `--integration TARGET`. Use a fully qualified libtest name with
  `--test`, for example `tests::below`. For this fixture,
  `--integration admission --test both_sides` checks both sides of a limit.
- Supply `--features a,b` or `--no-default-features` when the selected
  build requires it. Set `--cargo /absolute/path` to select a compiler
  driver. `--timeout` bounds each Cargo invocation in seconds, default 120.
- Repeat `--def` to include multiple ordinary free functions. The scanner
  considers comparisons, boolean operators, arithmetic, selected integer
  methods and zero/one literals. It skips comments, quoted text and
  nested containers at file scope. Use `--at BYTE` for a zero-based
  token offset from the preview. A single offset can take repeated
  `--with TOKEN` restrictions from that operator family. `--pair` requires
  two sites and adds every joint replacement to the individual trials.
- The profile excludes attributed or generic functions, methods, generated
  code and test modules. It is a token scanner. Check the sites for
  generics, closures and other ambiguous operator spellings.
- `--report NEW.json` saves stdout. `--evidence NEW.lang` saves the
  repair-lang program used to recheck the observed verdicts and totals.
  Both require unused paths. Replay with `langc check --json` from
  repair-lang. The replay takes the harness observations as inputs.

## How results are decided

Each control and each trial starts from captured Git blobs with a fresh
working tree and target directory. The runner skips checkout filters,
disables Rust compiler wrappers and incremental compilation, and verifies
all tracked file contents after the test. It checks that Cargo reported a
successful build, a matching test artifact in the private target directory,
and the selected source as a crate root or compiler dependency. It requires
one matching test row, one consistent summary and the expected exit code.
A test must run and pass twice before any mutation starts.

| Result | Meaning |
| --- | --- |
| 0, all-killed | The exact test failed twice on every mutant. |
| 1, survivors | At least one mutant passed twice, with every trial resolved. |
| 2, incomplete | A control failed or a trial is unresolved. Invalid input also exits 2. |

Build errors, ignored or filtered tests, timeouts, conflicting runs, changed
tracked files, missing evidence and unrecognized harness output provide no
kill. A survivor is a reason to inspect the test or consider equivalent
behavior. It does not determine the desired behavior.

Limits include 8,192 regular files, a 32 MiB Git batch, 256 KiB selected
source, 32 mutation sites, 96 trials and 4 MiB of output per stream per run.
Symlinks, submodules and conflicted indexes are refused. Keep local path
dependencies in the snapshot. Standard Cargo and libtest output are
required. Custom harnesses and cross-target runners are outside this profile.

## Verification

`make check` and `make check-sanitize` run C checks and execute only the
included trusted, dependency-free Rust workspace in temporary Git repos.
They cover an unstaged source difference, stale plans, missing locks,
compiled and uncompilable mutants, filtered and ignored tests, nested names
and a test that writes a file once per checkout. The fixture exercises the
below, equal and above cases of the shared-limit rule from
[repair-library](https://github.com/MavenRain/repair-library).
Set `CARGO` to override the default `~/.cargo/bin/cargo`. Git must be
available at `/usr/bin/git`. The verdict policy extends the original
[mutation laws](https://github.com/MavenRain/repair-mutate/blob/c55242d6373ec3c59d26ff27ba3eb961e1d033f2/core/workflows/mutation.lang).

Build with GNU Make and a C99 compiler on a POSIX system. Set
`REPAIR=/absolute/path/to/repair-lang/build/langc` if it is outside
`~/Documents/repair-lang`. Keep the checker available at runtime. Rebuild
with a fresh `OUT` directory if you change compilers. Optional `make install`
creates a new symlink under `~/.local/bin` or `BINDIR`. Keep the checkout
and its build directory in place.

The bounded JSON reader, content hash and embedding utility in `core`
derive from [repair-mutate](https://github.com/MavenRain/repair-mutate/tree/c55242d6373ec3c59d26ff27ba3eb961e1d033f2/core).
Available under [MIT](LICENSE-MIT) or [Apache-2.0](LICENSE-APACHE).
