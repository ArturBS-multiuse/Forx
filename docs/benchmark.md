# Benchmarks

The repository contains four deterministic workloads:

| Workload | Operation | Expected output |
| --- | --- | ---: |
| `fib.fx` | Recursive Fibonacci, `fib(32)` | `2178309` |
| `loop.fx` | 30 million integer-loop iterations | `30000000` |
| `sieve.fx` | Sieve of Eratosthenes through 5,000,000 | `348513` |
| `compare.fx` | Eight ordered integer cases over 8 million iterations | `36000000` |

## Reproduce locally

Build or obtain two compiler executables from the same machine/toolchain: a baseline revision and the candidate revision. Each compiler must have the Forx runtime archives in its adjacent `bin` directory.

```bash
FORX_BASELINE=/path/to/baseline/bin/forx-linux-x86_64 \
FORX_CANDIDATE=/path/to/candidate/bin/forx-linux-x86_64 \
BENCH_RUNS=5 \
python3 benchmarks/run.py
```

The runner compiles every workload with both compilers before timing. It performs a warm-up, verifies output on every execution, alternates which compiler runs first, and reports the median runtime over the requested repetitions. Compilation time is excluded. A machine-readable `benchmark-results.json` report includes individual samples and host metadata.

## Latest CI A/B run — 2026-12-24 (PR #19)

The latest completed A/B run was produced by the `benchmark-ab` GitHub Actions job for PR #19. It compared base commit `f7bda1907f37dc0769f4f051aa74ef3b9e20c165` with the PR merge candidate `4434f1ae2eb2e3e9ec35c1d9d7e841f2fe0b7cd6` (PR head `cc48e1cba64e296700cffd446456ff3efc93e9ff`).

Host: Ubuntu 24.04.5 LTS, Linux kernel `7.0.0-1020-azure`, glibc `2.39`, AMD EPYC 9V45 96-Core Processor. Five timed repetitions per workload; medians are process wall-clock time, including process startup but excluding compilation. Both revisions were built in the same workflow with the same toolchain and shared runtime archives. Every run produced its expected output.

| Benchmark | Base median | PR candidate median | Speedup |
| --- | ---: | ---: | ---: |
| Fibonacci `fib(32)` | 23.245 ms | 23.388 ms | 0.994x |
| Integer loop (30M) | 9.949 ms | 10.013 ms | 0.994x |
| Sieve (5M) | 61.566 ms | 62.453 ms | 0.986x |
| `compare` (8 cases, 8M iterations) | 9.245 ms | 9.540 ms | 0.969x |

The geometric mean speedup across these four workloads is **0.986x** (about 1.5% slower for the candidate). PR #19 changes the Windows x86-64 code generator and regression tests, not Linux code generation. The small Linux differences should therefore be treated as run-to-run measurement variation, not as evidence that this PR regresses Linux performance. These figures describe this runner and workload set only.

The full machine-readable report, including individual samples and host metadata, is available from the [PR #19 benchmark workflow run](https://github.com/ArturBS-multiuse/Forx/actions/runs/51668441172).
 
## Pull-request CI

For a pull request, the benchmark job checks out both the candidate and its base revision, builds both compilers with the same optimization flags, and links each against the same runtime archives. It then runs the A/B harness and uploads `benchmark-results.json` as a workflow artifact.

Results are host-specific microbenchmarks, not universal performance guarantees. Compare the baseline and candidate values from the same run; do not compare raw milliseconds from different runners or unrelated historical environments.
