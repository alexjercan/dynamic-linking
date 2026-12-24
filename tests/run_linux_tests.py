"""Run the Linux regression scripts and print timing and failure logs."""

import argparse
from concurrent.futures import ThreadPoolExecutor, as_completed
import os
from pathlib import Path
import subprocess
import sys
from time import monotonic


MAX_DEFAULT_JOBS = 4
CPUS_PER_JOB = 2  # Each test can start a compiler, Xvfb, or more tests in parallel.
MESA_THREADS = 2


def run_test(path, env):
    start = monotonic()
    result = subprocess.run([sys.executable, path], env=env, stdout=subprocess.PIPE,
                            stderr=subprocess.STDOUT, text=True, errors="replace")
    return result.returncode, monotonic() - start, result.stdout if result.returncode else ""


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("tests", nargs="+", type=Path)
    args = parser.parse_args()
    default_jobs = min(MAX_DEFAULT_JOBS, max(1, len(os.sched_getaffinity(0)) // CPUS_PER_JOB))
    try:
        jobs = int(os.environ.get("TEST_JOBS", default_jobs))
    except ValueError:
        parser.error("TEST_JOBS must be a positive integer")
    if jobs < 1:
        parser.error("TEST_JOBS must be a positive integer")
    jobs = min(jobs, len(args.tests))

    env = os.environ.copy()
    env.setdefault("LP_NUM_THREADS", str(MESA_THREADS))
    start = monotonic()
    failed = []
    print(f"Running {len(args.tests)} Linux tests with {jobs} jobs", flush=True)
    pool = ThreadPoolExecutor(max_workers=jobs)
    try:
        tests = {pool.submit(run_test, path, env): path for path in args.tests}
        for test in as_completed(tests):
            code, duration, output = test.result()
            path = tests[test]
            if code:
                failed.append(str(path))
                print(f"FAIL {path} ({duration:.1f}s, exit {code})")
                print(output.rstrip(), flush=True)
            else:
                print(f"PASS {path} ({duration:.1f}s)", flush=True)
    finally:
        pool.shutdown(cancel_futures=True)

    print(f"{len(tests) - len(failed)} passed, {len(failed)} failed in {monotonic() - start:.1f}s")
    if failed:
        print("Failed tests: " + ", ".join(failed))
    return bool(failed)


if __name__ == "__main__":
    sys.exit(main())
