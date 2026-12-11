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

## Latest CI A/B run — 2026-12-09

The PR #11 benchmark run compared base revision `76224e328e03` (Forx 1.2.00) with candidate revision `1874762977ae` (Forx 1.2.01). Both compilers used the same build flags and runtime archives on the same runner.

Host: Linux kernel `7.0.0-1020-azure`, glibc `2.39`, AMD EPYC 9V74 (80-Core Processor). Five timed repetitions per workload; medians are process wall-clock time, including process startup but excluding compilation. Every run produced its expected output.

| Benchmark | Baseline median | Forx 1.2.01 median | Speedup |
| --- | ---: | ---: | ---: |
| Fibonacci `fib(32)` | 33.067 ms | 29.534 ms | 1.120x |
| Integer loop (30M) | 27.567 ms | 20.090 ms | 1.372x |
| Sieve (5M) | 86.842 ms | 85.969 ms | 1.010x |
| `compare` (8 cases, 8M iterations) | 27.415 ms | 17.073 ms | 1.606x |

The geometric mean speedup across these four workloads is **1.256x**. The sieve result is effectively close to parity; the strongest measured gain is the multi-case `compare` workload. These figures describe this runner and workload set only.

## Pull-request CI

For a pull request, the benchmark job checks out both the candidate and its base revision, builds both compilers with the same optimization flags, and links each against the same runtime archives. It then runs the A/B harness and uploads `benchmark-results.json` as a workflow artifact.

Results are host-specific microbenchmarks, not universal performance guarantees. Compare the baseline and candidate values from the same run; do not compare raw milliseconds from different runners or unrelated historical environments.
