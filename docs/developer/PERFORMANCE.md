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
LC_ALL=C python3 tests/measure_performance.py build
```

(`LC_ALL=C` ensures C-locale decimal points in the benchmark output.)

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

## Follow-up pass results

A second Release pass on Linux x86-64, Qt 6.12.1 (`175f8c5` baseline vs the
optimized working tree) measured:

| Core workload | Before (ms) | After (ms) | Speedup | Peak before (MiB) | Peak after (MiB) |
| --- | ---: | ---: | ---: | ---: | ---: |
| Append 5,000 prepared math cells to the model | 290.4 | 4.9 | 59.3× | 51.1 | 51.4 |
| Clear outputs and undo across 5,000 math cells | 103.9 | 2.3 | 45.5× | 46.2 | 46.4 |
| Complete a prefix 20 times over 10,000 symbols, limit 30 | 82.3 | 47.4 | 1.74× | 37.1 | 36.3 |
| Search 20 times over 10,000 symbols, limit 100 | 82.5 | 47.3 | 1.75× | 37.1 | 36.5 |
| Parse, clean and restyle a 100,000-row plot script three times | 43.6 | 10.9 | 4.00× | 62.0 | 61.1 |
| Save 10,000 math cells | 41.6 | 8.3 | 5.03× | 51.8 | 51.6 |
| Load 10,000 math cells | 35.0 | 23.0 | 1.53× | 89.1 | 80.0 |
| Save 32 embedded image payloads of 1 MiB each | 34.9 | 33.6 | 1.04× | 70.2 | 70.2 |

| UI workload (RSS MiB at 2 s) | Before (MiB) | After (MiB) | Change |
| --- | ---: | ---: | ---: |
| Linear result visible | 172.4 | 162.0 | −10.4 MiB |
| Long formula visible (`math2d`) | 294.5 | 162.4 | −132.1 MiB (−44.9%) |
| Cells collapsed | 186.4 | 177.6 | −8.8 MiB |
| Short formula visible | 169.1 | 158.8 | −10.3 MiB |
| Welcome notebook (warm cache) | 188.5 | 178.5 | −10.0 MiB, 0 child `maxima` processes |
| Empty notebook (warm cache) | 148.6 | 136.2 | −12.4 MiB, 0 child `maxima` processes |

Key changes in the follow-up pass:

- **Outline model.** Indexed page and cell lookups with hash maps (`O(1)`),
  emitted incremental `rowsInserted` for tail appends, and avoided linear
  scans during `dataChanged` notifications.
- **2D math rendering.** Interned `QFont` objects per layout, recorded command
  bounds for viewport-clipped painting, released the parsed AST immediately
  after layout, and bound `MathFormulaItem` to the `Flickable` viewport.
- **Lazy QML & symbol index cache.** Converted dialogs and file dialogs to
  `Loader`s, wrapped `SliderPanel` and the Markdown editor in `Loader`s,
  deactivated hidden `DockPanel` content, and cached `apropos("")` results on
  disk keyed by Maxima executable path, size, and modification time.
- **Maxima reference search & completions.** Added ASCII case-insensitive fast
  paths, avoided allocating lowercased symbol copies, checked heap thresholds
  and capped the `seen` set on eviction, and deferred candidate metadata.
- **Plots.** Replaced full-string `\r\n` copies with `QStringView` preamble
  scanning and zero-copy bulk body copying (`appendPlotBodySkippingUnsetOutput`).
- **Notebook serialization.** Streamed indented JSON cell output directly into
  a byte buffer and added a streaming UTF-8 JSON + base64 reader with
  incremental SHA-256 hashing for `fromJson()` and `loadFromFile()`.

## Remaining costs and scope

On Linux x86-64 with Qt 6.12.1 and Kirigami, mapped shared libraries and the
executable account for ~85–88 MiB of `RssFile` before application heap
allocations (compared with ~71 MiB total RSS for a minimal empty
`Kirigami.ApplicationWindow`). Exports still retain snapshots, and the
200-command undo history can hold large outputs or images. Profile those paths
with representative workloads before changing retention or the file format.

These measurements cover synthetic workloads in the main process. They exclude
child-process memory, live CAS computation, full PDF export and long editing
sessions. They do not establish leak freedom or predict Windows performance.
