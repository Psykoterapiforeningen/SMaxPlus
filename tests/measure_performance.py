"""Run the optional Linux benchmarks described in docs/developer/PERFORMANCE.md."""

import json
import os
from pathlib import Path
from statistics import median
import subprocess
import sys
import tempfile
import time


def measure_ui(executable, notebook, env):
    with subprocess.Popen([executable, notebook], env=env) as app:
        try:
            time.sleep(2)
            if app.poll() is not None:
                raise RuntimeError(f"SMaxPlus exited during startup with code {app.returncode}")
            status = Path(f"/proc/{app.pid}/status").read_text().splitlines()
            return int(next(line.split()[1] for line in status if line.startswith("VmRSS:")))
        finally:
            app.terminate()
            try:
                app.wait(timeout=5)
            except subprocess.TimeoutExpired:
                app.kill()


def measure(build, home):
    env = dict(os.environ, HOME=str(home), XDG_RUNTIME_DIR=str(home),
               XDG_CONFIG_HOME=str(home / "config"), XDG_CACHE_HOME=str(home / "cache"),
               XDG_DATA_HOME=str(home / "data"), QT_QPA_PLATFORM="offscreen",
               QT_QUICK_CONTROLS_STYLE="Fusion")
    bench = build / "tests" / "bench_performance"
    print("Workload            Median ms    Peak RSS MiB")
    for op, size in (("append", 5000), ("clear", 5000), ("completion", 10000),
                     ("search", 10000), ("plot", 100000), ("save", 10000),
                     ("load", 10000), ("image", 32)):
        samples = [subprocess.check_output([bench, op, str(size)], env=env, text=True,
                                          timeout=90).split() for _ in range(3)]
        ms = median(float(row[0]) for row in samples)
        peak = median(int(row[1]) for row in samples) / 1024
        print(f"{op:12} {size:6} {ms:10.3f} {peak:15.1f}", flush=True)

    print("\nOutput mode       RSS MiB at 2 s")
    for mode in ("linear", "math2d", "collapsed", "plain"):
        notebook = home / f"{mode}.smax"
        cells = [dict(id=str(i), type="math", input="x;", collapsed=mode == "collapsed",
                      outputViewMode="linear" if mode == "linear" else "math2d",
                      outputLinear="x", outputLatex="x+1" if mode == "plain" else "x+" * 1800 + "x",
                      output2D="x" if mode == "plain" else "x\n" * 2000) for i in range(12)]
        notebook.write_text(json.dumps(dict(title="Perf", cells=cells)), encoding="utf-8")
        rss = median(measure_ui(build / "smaxplus", notebook, env) for _ in range(3))
        print(f"{mode:12} {rss / 1024:18.1f}", flush=True)


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as workdir:
        measure(Path(sys.argv[1] if len(sys.argv) > 1 else "build").resolve(), Path(workdir))
