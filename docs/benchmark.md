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

## Pull-request CI

For a pull request, the benchmark job checks out both the candidate and its base revision, builds both compilers with the same optimization flags, and links each against the same runtime archives. It then runs the A/B harness and uploads `benchmark-results.json` as a workflow artifact.

Results are host-specific microbenchmarks, not universal performance guarantees. Compare the baseline and candidate values from the same run; do not compare raw milliseconds from different runners or unrelated historical environments.
