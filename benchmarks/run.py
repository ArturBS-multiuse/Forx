#!/usr/bin/env python3
"""A/B benchmark runner for the Forx compiler.

Compile each workload once with the baseline and candidate compilers, verify
identical expected output, then report median runtime-only measurements.
"""

from __future__ import annotations

import json
import os
import platform
import statistics
import subprocess
import sys
import tempfile
import time
from datetime import datetime, timezone
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]
CASES = (
    ("fib", "fib.fx", "2178309"),
    ("integer_loop", "loop.fx", "30000000"),
    ("sieve_5m", "sieve.fx", "348513"),
    ("compare_8_cases", "compare.fx", "36000000"),
)


def run_checked(command: list[str], *, timeout: int = 180) -> subprocess.CompletedProcess[str]:
    result = subprocess.run(
        command,
        cwd=ROOT,
        text=True,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        timeout=timeout,
        check=False,
    )
    if result.returncode != 0:
        raise RuntimeError(
            f"Command failed ({result.returncode}): {' '.join(command)}\n"
            f"stdout:\n{result.stdout}\nstderr:\n{result.stderr}"
        )
    return result


def compile_case(compiler: Path, source: Path, output: Path) -> None:
    run_checked([str(compiler), "build", str(source), "-o", str(output)])


def measure(binary: Path, expected: str, runs: int) -> tuple[float, list[float]]:
    warmup = run_checked([str(binary)], timeout=180)
    actual = warmup.stdout.strip()
    if actual != expected:
        raise RuntimeError(
            f"{binary.name} produced {actual!r}; expected {expected!r}. "
            f"stderr: {warmup.stderr}"
        )

    samples: list[float] = []
    for _ in range(runs):
        started = time.perf_counter_ns()
        result = run_checked([str(binary)], timeout=180)
        elapsed_ms = (time.perf_counter_ns() - started) / 1_000_000
        actual = result.stdout.strip()
        if actual != expected:
            raise RuntimeError(
                f"{binary.name} produced {actual!r}; expected {expected!r}. "
                f"stderr: {result.stderr}"
            )
        samples.append(elapsed_ms)
    return statistics.median(samples), samples


def cpu_model() -> str:
    try:
        for line in Path("/proc/cpuinfo").read_text(encoding="utf-8").splitlines():
            if line.lower().startswith("model name"):
                return line.split(":", 1)[1].strip()
    except OSError:
        pass
    return platform.processor() or "unknown"


def main() -> int:
    baseline_text = os.environ.get("FORX_BASELINE")
    candidate_text = os.environ.get("FORX_CANDIDATE")
    if not baseline_text or not candidate_text:
        print("Set FORX_BASELINE and FORX_CANDIDATE to executable compiler paths.", file=sys.stderr)
        return 2

    baseline = Path(baseline_text).resolve()
    candidate = Path(candidate_text).resolve()
    for compiler in (baseline, candidate):
        if not compiler.is_file() or not os.access(compiler, os.X_OK):
            print(f"Compiler is missing or not executable: {compiler}", file=sys.stderr)
            return 2

    runs = int(os.environ.get("BENCH_RUNS", "5"))
    if runs < 1 or runs > 30:
        print("BENCH_RUNS must be between 1 and 30.", file=sys.stderr)
        return 2

    results: list[dict[str, object]] = []
    with tempfile.TemporaryDirectory(prefix="forx-bench-") as temporary:
        work = Path(temporary)
        for name, filename, expected in CASES:
            source = ROOT / "benchmarks" / filename
            base_binary = work / f"{name}-baseline"
            candidate_binary = work / f"{name}-candidate"
            compile_case(baseline, source, base_binary)
            compile_case(candidate, source, candidate_binary)

            # Alternate timing order to reduce systematic thermal/order bias.
            base_samples: list[float] = []
            candidate_samples: list[float] = []
            measure(base_binary, expected, 1)
            measure(candidate_binary, expected, 1)
            for iteration in range(runs):
                order = (
                    ((baseline, base_binary, base_samples), (candidate, candidate_binary, candidate_samples))
                    if iteration % 2 == 0
                    else ((candidate, candidate_binary, candidate_samples), (baseline, base_binary, base_samples))
                )
                for _compiler, binary, samples in order:
                    started = time.perf_counter_ns()
                    completed = run_checked([str(binary)], timeout=180)
                    elapsed = (time.perf_counter_ns() - started) / 1_000_000
                    actual = completed.stdout.strip()
                    if actual != expected:
                        raise RuntimeError(
                            f"{binary.name} produced {actual!r}; expected {expected!r}"
                        )
                    samples.append(elapsed)

            base_median = statistics.median(base_samples)
            candidate_median = statistics.median(candidate_samples)
            results.append(
                {
                    "benchmark": name,
                    "expected_output": expected,
                    "baseline_median_ms": round(base_median, 3),
                    "candidate_median_ms": round(candidate_median, 3),
                    "speedup": round(base_median / candidate_median, 4) if candidate_median else None,
                    "baseline_samples_ms": [round(value, 3) for value in base_samples],
                    "candidate_samples_ms": [round(value, 3) for value in candidate_samples],
                }
            )

    report = {
        "timestamp_utc": datetime.now(timezone.utc).isoformat(),
        "platform": platform.platform(),
        "kernel": platform.release(),
        "cpu": cpu_model(),
        "runs": runs,
        "baseline_compiler": str(baseline),
        "candidate_compiler": str(candidate),
        "results": results,
    }
    report_path = ROOT / "benchmark-results.json"
    report_path.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")

    print(f"Host: {report['platform']} | CPU: {report['cpu']} | repetitions: {runs}")
    print("| Benchmark | Baseline median (ms) | Candidate median (ms) | Speedup |")
    print("| --- | ---: | ---: | ---: |")
    for result in results:
        print(
            f"| {result['benchmark']} | {result['baseline_median_ms']:.3f} | "
            f"{result['candidate_median_ms']:.3f} | {result['speedup']:.3f}x |"
        )
    print(f"JSON report: {report_path}")
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except (OSError, RuntimeError, subprocess.TimeoutExpired, ValueError) as error:
        print(f"benchmark error: {error}", file=sys.stderr)
        raise SystemExit(1)
