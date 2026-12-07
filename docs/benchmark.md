# Benchmark

The benchmark is distributed as the separate `Forx-benchmark-0.1.00` package. It compares Forx with Python, Java, C, Go, Rust, and JavaScript (Node.js) on recursive Fibonacci, an integer loop, and an Eratosthenes sieve. The runner verifies each output before recording a time.

## Latest recorded run

Linux x86-64, kernel 6.18.64, glibc 2.41, AMD EPYC 9V74 (3 vCPUs), Forx 0.1.00. Three timed repetitions per workload; median wall-clock process time is reported. Build time is excluded. Java and other runtimes include process startup.

| Language | fib | loop | sieve | vs C (geometric mean) |
| --- | --- | --- | --- | --- |
| Python | 696.0 ms | 8474.4 ms | 2790.6 ms | 59.10x |
| C | 12.5 ms | 92.1 ms | 69.0 ms | 1.00x |
| Forx | 110.2 ms | 293.5 ms | 287.0 ms | 4.88x |
| Go | 27.2 ms | 96.6 ms | 63.8 ms | 1.28x |
| Rust | 15.4 ms | 70.0 ms | 59.8 ms | 0.93x |
| JavaScript | 116.4 ms | 669.0 ms | 148.0 ms | 5.25x |

was not installed. Forx is 5x slower than C by geometric mean on this workload set; it is not the fastest implementation in this comparison. These microbenchmarks are not representative of all programs. See the benchmark package's `results.json` for raw medians and host metadata.

Remembering that tests was executed in a positivo vision c14 computer, with 2 cores and 1 thread/core and 8gib of RAM.