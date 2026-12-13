# Performance and memory audit

The largest time savings came from removing repeated scans of every cell. The
largest reductions in resident memory came from streaming embedded images to
disk and avoiding layout for hidden math and text outputs.

## Reproduce the measurements

On Linux with Python 3 and the [build dependencies](BUILDING.md), run these
commands from the project root.

```bash
cmake -B build -G Ninja -DBUILD_TESTING=ON -DCMAKE_BUILD_TYPE=Release
cmake --build build --target smaxplus bench_performance
python3 tests/measure_performance.py build
```

The runner creates a temporary profile and synthetic notebooks. Each reported
number is the median of three fresh processes. Use the same compiler, build
type, Qt version, display settings and machine when comparing changes.
The benchmark has no timing thresholds and is excluded from normal builds.

## Results

These measurements compare revision `d2b445c` with the optimized version on
Linux x86-64, Qt 6.12.1, Release. Both builds used the same benchmark source.
The C++ benchmark uses `QElapsedTimer` around the named operation. Peak resident
memory (RSS) comes from `getrusage(RUSAGE_SELF)` and includes fixture creation.
For the load case that includes saving the test file before starting the timer.

| Core workload | Before (ms) | After (ms) | Peak before (MiB) | Peak after (MiB) |
| --- | ---: | ---: | ---: | ---: |
| Append 5,000 prepared math cells to the model | 296.8 | 3.0 | 62.1 | 62.3 |
| Clear outputs and undo across 5,000 math cells | 1,083.2 | 2.0 | 56.5 | 56.4 |
| Complete a prefix 20 times over 10,000 symbols, limit 30 | 109.3 | 88.4 | 53.1 | 49.8 |
| Search 20 times over 10,000 symbols, limit 100 | 207.7 | 81.2 | 56.4 | 50.1 |
| Parse, clean and restyle a 100,000-row plot script three times | 168.3 | 49.7 | 98.1 | 75.0 |
| Save 10,000 math cells | 36.9 | 33.2 | 76.1 | 59.8 |
| Load 10,000 math cells | 24.1 | 24.0 | 92.3 | 86.5 |
| Save 32 embedded image payloads of 1 MiB each | 103.0 | 28.6 | 217.7 | 81.2 |

The UI benchmark samples the application's `VmRSS` in `/proc` two seconds
after launch with Qt offscreen and the Fusion controls style. Each notebook
has 12 cells. The stress cases store a linear result of `x`, an expression with
1,800 additions and 2,000 lines of Unicode output per cell. The control case
uses short results in every representation.

| UI workload | RSS before (MiB) | RSS after (MiB) |
| --- | ---: | ---: |
| Linear result visible | 358.1 | 180.5 |
| Long formula visible | 331.9 | 302.3 |
| Cells collapsed | 504.7 | 193.2 |
| Short formula visible | 176.2 | 176.3 |

Loading time and memory for short visible formulas were effectively unchanged.
Small differences vary between runs. The UI samples depend on startup speed,
window geometry, fonts and the number of instantiated delegates.

## Findings and changes

- **Cell model and undo.** Appending a cell now updates only its index entries.
  Clearing outputs or undoing the clear sends one range notification. Evaluation
  and plot updates identify the changed roles so unrelated views can skip work.
- **Notebook files and images.** Saves write one JSON cell at a time through
  `QSaveFile`. Embedded binary data is encoded in 48 KiB blocks. Tests compare
  the result byte for byte with `toJson()`. Linked raster images use header
  reads, and Save As shares the cell storage until a relative path changes.
- **QML.** Hidden output views release formula, text and preview inputs. The
  notebook retains the original results for reopening, copying and export.
- **Plots.** The script parser scans line views and avoids splitting large data
  blocks into strings. Each notebook schedules two concurrent Gnuplot previews
  at most. A queued preview can wait longer when many cells request plots.
- **Reference and MCP.** Limited searches retain the highest-ranked results and
  defer constructing indexed result maps. The manual cache evicts old entries
  at an estimated 4 MiB of text and string objects. Socket reads resume scanning
  at the end of the previously checked partial line.

## Remaining costs and scope

Opening a notebook still reads the complete JSON file. Large embedded images
can coexist with their encoded representation during loading. Exports retain
snapshots, and the 200-command undo history can hold large outputs or images.
Profile those paths with representative workloads before changing retention
or the file format.

These measurements cover synthetic workloads in the main process. They exclude
child-process memory, live CAS computation, full PDF export and long editing
sessions. They do not establish leak freedom or predict Windows performance.
