# SMaxPlus Documentation Index & Maintenance Guide

**Scope:** every file under `docs/`, the contract that binds those files together, and the
maintenance steps that keep them consistent with the source tree.

**Project:** SMaxPlus, application ID `dk.insanitysmp.smaxplus`
([`CMakeLists.txt`](../CMakeLists.txt) for the default version,
[`developer/ARCHITECTURE.md`](developer/ARCHITECTURE.md) for the ID).

**Authority:** [`developer/ARCHITECTURE.md`](developer/ARCHITECTURE.md) and
[`developer/BUILDING.md`](developer/BUILDING.md) are the baseline for terminology and build
targets; [`GLOSSARY.md`](GLOSSARY.md) is the canonical vocabulary. When this index and the
source tree disagree, the source tree wins.

**Related documents:** [`../README.md`](../README.md) (user-facing overview),
[`../CONTRIBUTING.md`](../CONTRIBUTING.md) (contribution workflow),
[`../AGENTS.md`](../AGENTS.md) (documentation rules for agents), and
[`developer/CODE_STANDARDS.md`](developer/CODE_STANDARDS.md) (normative conventions and the
full documentation-update checklist).

---

## 1. Purpose & Responsibility

`docs/` is the written counterpart to the source tree. It has four jobs:

1. **State the architecture once.** `ARCHITECTURE.md` carries the subsystem diagram, the file
   map, and the CI narrative; the module documents link to it instead of repeating it.
2. **Fix the vocabulary.** `GLOSSARY.md` defines every recurring term — *cell*, *cell ID*,
   *captured plot*, *bound Plot cell*, *dock panel*, *tool view*, *trust state* — with the
   exact code spelling and the file that defines it.
3. **Document each subsystem against its headers.** Every module document opens with its
   authoritative source files, documents the public surface with exact signatures where the
   subsystem exposes one, and includes a verified usage example; several end with a source map.
4. **Serve two audiences from one tree.** `docs/developer/` is for contributors and agents;
   `docs/user/` is task-oriented and jargon-free. Both use the same vocabulary.

### 1.1 What this file owns

| Area | Owned here |
| --- | --- |
| Index | The complete document map in §2.4 |
| Layers | Layer order and audience paths in §3 |
| Link contract | Relative-path and anchor rules in §5 |
| Update routing | Which change updates which file in §6 |
| Maintenance | The repeatable workflow in §7 |
| Drift register | Baseline claims that no longer match the tree, in §8 |
| Walkthrough | A verified index → module → source navigation in §9 |

### 1.2 What this file does not own

- **Architecture content.** Subsystem descriptions, diagrams, and the repository map live in
  [`developer/ARCHITECTURE.md`](developer/ARCHITECTURE.md).
- **Build commands and dependencies.** These live in
  [`developer/BUILDING.md`](developer/BUILDING.md); this index does not restate them.
- **Term definitions.** Use [`GLOSSARY.md`](GLOSSARY.md), not this page.
- **In-app help.** The built-in **SMaxPlus Guide**, **Maxima Guide**, and **Gnuplot Guide**
  live in [`../src/qml/GuidePage.qml`](../src/qml/GuidePage.qml) and are user-facing product
  content, not repository documentation.
- **Contribution policy.** See [`../CONTRIBUTING.md`](../CONTRIBUTING.md) and
  [`developer/CODE_STANDARDS.md`](developer/CODE_STANDARDS.md).

---

## 2. Public Surface: Document Set, Metadata, and Link Forms

### 2.1 What "public API" means for `docs/`

`docs/` exports **no compiled symbols**. It is plain Markdown and is not referenced by
[`CMakeLists.txt`](../CMakeLists.txt): there is no `install()` rule for `docs/`, no QML or
test target reads it, and no CI workflow validates it. The stable surface is therefore the
file set, the metadata keys, the link forms, and the invariants below.

| Surface | Definition | Verified in |
| --- | --- | --- |
| File set | 22 Markdown files: this index, `GLOSSARY.md`, 18 files in `developer/`, 2 in `user/` | `docs/` tree |
| Metadata keys | `Scope:`, `Audience:`, `Authority:`/`Terminology:`, `Related documents:` in module documents | §2.2 |
| Link forms | Relative paths from the document's own directory, plus GitHub anchor slugs | §2.3, §5 |
| Invariants | D1–D8 below | This file |

### 2.2 Metadata contract

Module documents open with a short block. The exact keys in use, and where they are optional:

| Key | Meaning | Required? | Observed usage |
| --- | --- | --- | --- |
| `# Title` | H1 naming the subsystem or audience | yes | Every file |
| `**Scope:**` | What the file covers and what it excludes | yes for module docs | `CI.md`, `CODE_STANDARDS.md`, `QML_UI.md`, `TESTING.md` |
| `**Audience:**` | Who should read it | optional | `QML_UI.md` |
| `**Authority:**` / `**Terminology:**` | Baseline documents that outrank local prose | yes for module docs | `CODE_STANDARDS.md`, `QML_UI.md` |
| `**Authoritative sources:**` | Header/`.cpp`/test paths that the API claims come from | yes for module docs | `DATA_MODEL.md`, `PERSISTENCE.md`, `EXPORT.md`, engine docs, `MCP.md` |
| `**Related documents:**` | Cross-links that must stay valid | recommended | `CI.md`, `TESTING.md`, `MCP.md` |
| `[NEEDS REVIEW: reason]` | Unresolved or unverified claim | wherever needed | `PERSISTENCE.md`, `TESTING.md`, `MATH_RENDERING.md` |

`ARCHITECTURE.md` and `BUILDING.md` predate this block and use a plain introduction plus
links; `GLOSSARY.md` opens with a Purpose section instead. Do not retrofit the baseline
documents for style alone.

### 2.3 Link forms (exact syntax)

All internal links are relative to the **containing file's directory**. Observed forms:

| From | To another doc | To a source file |
| --- | --- | --- |
| `docs/README.md` | `[text](developer/GNUPLOT_ENGINE.md)` | `[text](../src/engine/GnuplotEngine.h)` |
| `docs/GLOSSARY.md` | `[text](developer/ARCHITECTURE.md)` | `[text](../src/app/CellModel.h)` |
| `docs/developer/*.md` | `[text](DATA_MODEL.md)` / `[text](../GLOSSARY.md)` | `[text](../../src/app/CellModel.h)` |
| `docs/user/*.md` | `[text](../GLOSSARY.md)` / `[text](../developer/BUILDING.md)` | not used; user docs link to docs, not headers |
| Repository root | `[text](docs/developer/BUILDING.md)` | — |

Anchors are GitHub heading slugs, not hand-written labels: lowercase, spaces become `-`,
punctuation is dropped. A real example is `TESTING.md#62-tool--suite-matrix`, which targets
`### 6.2 Tool → suite matrix`; the arrow and surrounding spaces produce the double hyphen.
Prefer an anchor only when the target heading is stable, and prefer a section number over a
line number.

Every link has the form `[label](target)`. `label` is required and should name the target,
not read “here”. `target` is required, must be relative, and must resolve from the containing
file; the optional `#fragment` is a heading slug. There is no default target and no supported
scheme for repository-internal files.

### 2.4 Document map

The table lists every file that exists under `docs/` (22 files including this index).

| Document | Layer | Audience | Owns | Primary sources |
| --- | --- | --- | --- | --- |
| `docs/README.md` (this file) | Index | All | Map, link contract, update routing, drift register | `docs/`, `CMakeLists.txt`, `AGENTS.md` |
| [`GLOSSARY.md`](GLOSSARY.md) | Vocabulary | All | Term definitions, exact declarations, vocabulary-centric flows | `src/app/`, `src/engine/`, `src/mcp/`, `src/qml/` |
| [`developer/ARCHITECTURE.md`](developer/ARCHITECTURE.md) | Baseline | All | Design goals, subsystem diagram, repository map, CI summary | `src/`, `tests/`, `.github/` |
| [`developer/BUILDING.md`](developer/BUILDING.md) | Baseline | Contributors, packagers | Dependencies, build/run/test commands, installers | `CMakeLists.txt`, `scripts/` |
| [`developer/DATA_MODEL.md`](developer/DATA_MODEL.md) | Core data | Model contributors | `CellType`, `NotebookCell`, `PlotSpec`, `ImageSpec`, `CellModel` roles, undo commands | `src/app/CellModel.*`, `UndoCommands.*`, `NotebookDocument.*` |
| [`developer/PERSISTENCE.md`](developer/PERSISTENCE.md) | Core data | Model contributors | `.smax` JSON v1 schema, `NotebookSerializer`, image paths, validation | `src/app/NotebookSerializer.*`, `WorkspaceManager.*` |
| [`developer/WORKSPACE.md`](developer/WORKSPACE.md) | Core data | Workspace contributors | Tabs, current document, inspector target, per-notebook orchestration, export snapshots | `src/app/WorkspaceManager.*`, `NotebookDocument.*` |
| [`developer/SETTINGS.md`](developer/SETTINGS.md) | Core data | Settings/UI contributors | KConfig groups, tool resolution, style/color scheme, dock-layout invariants | `src/app/AppSettings.*`, `SettingsDialog.qml`, `Main.qml` |
| [`developer/MAXIMA_ENGINE.md`](developer/MAXIMA_ENGINE.md) | Engine | CAS contributors | `MaximaSession`, marker protocol, FIFO queue, timeout/interrupt, `MaximaReference` touchpoints | `src/engine/MaximaSession.*`, `MaximaReference.*` |
| [`developer/GNUPLOT_ENGINE.md`](developer/GNUPLOT_ENGINE.md) | Engine | Plotting contributors | `GnuplotEngine`, themes, five plot modes, script validation, Maxima `.gp` restyling | `src/engine/GnuplotEngine.*` |
| [`developer/LATEX_ENGINE.md`](developer/LATEX_ENGINE.md) | Engine | LaTeX contributors | `LatexEngine`, source classification, document assembly, `pdflatex`/`dvisvgm`, trust gate, fallback | `src/engine/LatexEngine.*` |
| [`developer/MATH_RENDERING.md`](developer/MATH_RENDERING.md) | Engine | Rendering contributors | `MathAst`, `LatexParser`, `MathFormulaRenderer`, `MathFormulaItem`, `MaximaSymbolFormatter` | `src/math/*` |
| [`developer/EXPORT.md`](developer/EXPORT.md) | Output | Export contributors | `NotebookExporter`, Markdown/LaTeX/Maxima/PDF writers, assets, PDF object rendering | `src/app/NotebookExporter.*`, `WorkspaceManager.*` |
| [`developer/QML_UI.md`](developer/QML_UI.md) | Interface | UI contributors | Window chrome, cell cards, dock panels, tool views, dialogs, shortcuts, QML ↔ C++ boundary | `src/qml/`, `src/main.cpp` |
| [`developer/MCP.md`](developer/MCP.md) | Interface | Integration contributors | `McpBridge`/`McpServer`/`McpProtocol`/`McpTools`, NDJSON transport, tool catalog, guardrails | `src/mcp/*`, `src/main.cpp` |
| [`developer/CODE_STANDARDS.md`](developer/CODE_STANDARDS.md) | Process | Contributors, agents | C++/QML/CMake/test/doc rules, change-to-file matrix, checklists, commit rules | `AGENTS.md`, `CMakeLists.txt`, `tests/CMakeLists.txt` |
| [`developer/TESTING.md`](developer/TESTING.md) | Process | Test authors | `smax_add_test()`, the 26 registered suites, QML harness, tool skips, smoke test, adding a suite | `tests/CMakeLists.txt`, `tests/tst_*.cpp` |
| [`developer/CI.md`](developer/CI.md) | Process | Release maintainers | Workflows, composite actions, caching, packaging, artifacts, checksums, installer contract | `.github/`, `scripts/` |
| [`developer/LUA_EDITOR_ASSISTANCE.md`](developer/LUA_EDITOR_ASSISTANCE.md) | Engine | Engine and UI contributors | Lua cell editor assistance: current state, highlighting/lint/LSP option matrices, verified tool licences and footprints, the P2 cell-file and P3 syntax-diagnostic designs, effort and risk, decision checklist | `src/engine/Lua*`, `src/qml/LuaCellCard.qml`, `src/app/LuaCellFileStore.*` |
| [`user/USER_GUIDE.md`](user/USER_GUIDE.md) | User | End users | Task-oriented usage: cell types, evaluation, Inspector, layout, export, MCP setup, shortcuts | `src/qml/`, `src/app/` behavior |
| [`user/TROUBLESHOOTING.md`](user/TROUBLESHOOTING.md) | User | End users | Symptoms, causes, fixes, and diagnostic paths for tools, files, images, MCP, and theming | `src/main.cpp`, `src/app/`, `src/engine/` |

### 2.5 Build and installation status

| Property | Value | Evidence |
| --- | --- | --- |
| Build target | none — no CMake target compiles or installs `docs/` | [`CMakeLists.txt`](../CMakeLists.txt) installs only the binary, desktop entry, AppStream metadata, MIME file, and icon |
| Runtime dependency | none | Documentation is not packaged into the QML module |
| CI validation | none — no workflow checks links, anchors, or Markdown | `.github/workflows/` contains no docs step |
| Test coverage | none | [`tests/CMakeLists.txt`](../tests/CMakeLists.txt) registers only `tst_*` binaries |
| Manual verification | required | §7 |

### 2.6 Document invariants

1. **D1 — One subsystem, one document.** A subsystem is documented once; other files link to
   it. The layers in §3 make the owner obvious.
2. **D2 — Baseline first.** `ARCHITECTURE.md` and `BUILDING.md` define the shared picture;
   module documents add detail and may not contradict them without a drift entry in §8.
3. **D3 — Vocabulary is canonical.** New terms enter `GLOSSARY.md` first; code spellings beat
   UI labels.
4. **D4 — Claims cite source.** Every API statement names the header, `.cpp`, or test it came
   from.
5. **D5 — Examples are labeled.** A runnable or adapted example says which; see the
   `DATA_MODEL.md` and `PERSISTENCE.md` usage examples.
6. **D6 — Uncertainty is visible.** Unresolved behavior is marked
   `[NEEDS REVIEW: reason]`, never smoothed over.
7. **D7 — New files register here.** A new document gets a §2.4 row, related-document links
   in its neighbors, and an update route in §6.
8. **D8 — No duplicated tables.** Link to `ARCHITECTURE.md`, `BUILDING.md`,
   `CODE_STANDARDS.md`, or `TESTING.md` instead of copying their tables.

---

## 3. Audience, Layers, and Reading Order

### 3.1 Layer order

Read in the numbered order when learning the codebase: baseline and vocabulary first, module
details next, user documents last. When changing code, start from the layer that owns the
change. The ordering runs from the shared baseline, through the core data model and engines,
to the output, interfaces, process, and user layers.

| # | Layer | Documents |
| ---: | --- | --- |
| 1 | Baseline | `ARCHITECTURE.md`, `BUILDING.md` |
| 2 | Vocabulary | `GLOSSARY.md` |
| 3 | Core document layer | `DATA_MODEL.md`, `PERSISTENCE.md`, `WORKSPACE.md`, `SETTINGS.md` |
| 4 | Rendering engines | `MAXIMA_ENGINE.md`, `GNUPLOT_ENGINE.md`, `LATEX_ENGINE.md`, `MATH_RENDERING.md`, `LUA_EDITOR_ASSISTANCE.md` |
| 5 | Output | `EXPORT.md` |
| 6 | Interfaces | `QML_UI.md`, `MCP.md` |
| 7 | Process | `CODE_STANDARDS.md`, `TESTING.md`, `CI.md` |
| 8 | User | `USER_GUIDE.md`, `TROUBLESHOOTING.md` |

### 3.2 Audience paths

| Reader | Start | Then |
| --- | --- | --- |
| New contributor | [`BUILDING.md`](developer/BUILDING.md) | [`ARCHITECTURE.md`](developer/ARCHITECTURE.md) → [`GLOSSARY.md`](GLOSSARY.md) → `CODE_STANDARDS.md` |
| Model or persistence change | [`DATA_MODEL.md`](developer/DATA_MODEL.md) | [`PERSISTENCE.md`](developer/PERSISTENCE.md) → [`WORKSPACE.md`](developer/WORKSPACE.md) |
| Engine change | [`ARCHITECTURE.md`](developer/ARCHITECTURE.md) §4 | the matching `*_ENGINE.md` or `MATH_RENDERING.md` |
| Export or PDF change | [`EXPORT.md`](developer/EXPORT.md) | [`GNUPLOT_ENGINE.md`](developer/GNUPLOT_ENGINE.md) → [`MATH_RENDERING.md`](developer/MATH_RENDERING.md) |
| UI or settings change | [`QML_UI.md`](developer/QML_UI.md) | [`SETTINGS.md`](developer/SETTINGS.md) → [`WORKSPACE.md`](developer/WORKSPACE.md) |
| AI/MCP integration | [`MCP.md`](developer/MCP.md) | [`SETTINGS.md`](developer/SETTINGS.md) → [`WORKSPACE.md`](developer/WORKSPACE.md) |
| Test author | [`TESTING.md`](developer/TESTING.md) | `CODE_STANDARDS.md` §2.5 and §4.4 |
| Release maintainer | [`CI.md`](developer/CI.md) | [`BUILDING.md`](developer/BUILDING.md) installer tables |
| End user | [`USER_GUIDE.md`](user/USER_GUIDE.md) | [`TROUBLESHOOTING.md`](user/TROUBLESHOOTING.md) |

---

## 4. Key Data Flows & Dependencies

### 4.1 Reader flow

```text
repository README / CONTRIBUTING / AGENTS
    → docs/README.md              (this index: pick a layer and owner)
    → layer document              (module doc: API, flows, example)
    → authoritative header        (../../src/...: the code that wins)
    → tests/tst_*.cpp             (the behavior that is pinned down)
```

### 4.2 Maintainer flow

```text
code change
  → identify the owning layer (§3) and document (§6)
  → update that document against the header/tests
  → add or repair cross-links in neighbors and in §2.4
  → update README / ARCHITECTURE / BUILDING / GuidePage if the change is user-facing
  → record unresolved points as [NEEDS REVIEW: ...]
  → verify per §7
```

### 4.3 Document dependency direction

```text
ARCHITECTURE.md ──► module docs ──► source headers
BUILDING.md     ──► TESTING.md / CI.md ──► workflows, scripts
GLOSSARY.md     ──► module docs (terminology), never the reverse
CODE_STANDARDS.md ──► module docs (conventions), never the reverse
USER_GUIDE.md / TROUBLESHOOTING.md ──► developer docs (details), never the reverse
```

Module documents may link **down** to the baseline and vocabulary, and **sideways** to the
headers. They must not redefine terms owned by `GLOSSARY.md` or restate tables owned by
`ARCHITECTURE.md`/`BUILDING.md`.

### 4.4 Source-of-truth rules

| Question | Authoritative answer | Documents that must defer |
| --- | --- | --- |
| What does the code do? | The `.h`/`.cpp` and `tests/tst_*.cpp` | all prose |
| How is the app structured? | [`ARCHITECTURE.md`](developer/ARCHITECTURE.md) | this index, user docs |
| How do I build, run, or test? | [`BUILDING.md`](developer/BUILDING.md) | this index, user docs |
| What does a term mean? | [`GLOSSARY.md`](GLOSSARY.md) | every other document |
| What are the cell fields and roles? | [`DATA_MODEL.md`](developer/DATA_MODEL.md) | `QML_UI.md`, `WORKSPACE.md`, `EXPORT.md` |
| What is on disk in `.smax`? | [`PERSISTENCE.md`](developer/PERSISTENCE.md) | `DATA_MODEL.md` §2.11, `EXPORT.md` |
| How is a plot script built? | [`GNUPLOT_ENGINE.md`](developer/GNUPLOT_ENGINE.md) | `EXPORT.md`, `QML_UI.md` |
| How is a notebook tab owned? | [`WORKSPACE.md`](developer/WORKSPACE.md) | `QML_UI.md` |
| What are the settings keys and defaults? | [`SETTINGS.md`](developer/SETTINGS.md) | `MCP.md`, `TROUBLESHOOTING.md` |
| Which suites are registered? | [`TESTING.md`](developer/TESTING.md) + [`tests/CMakeLists.txt`](../tests/CMakeLists.txt) | `ARCHITECTURE.md` §8 until its drift is fixed |
| Which CI jobs exist? | [`CI.md`](developer/CI.md) + `.github/workflows/` | `ARCHITECTURE.md` §9 |
| Which conventions apply to a patch? | [`CODE_STANDARDS.md`](developer/CODE_STANDARDS.md) | module docs |

---

## 5. Cross-Linking Rules

### 5.1 Rules

1. **Relative, never absolute.** Use `developer/EXPORT.md` from `docs/`, `../GLOSSARY.md`
   from within a layer, and `../../src/...` for source. No `https://github.com/...` links for
   files inside this repository; reserve external URLs for Maxima, Gnuplot, KDE, and TeX
   documentation.
2. **Depth matches the directory.** `docs/` → no prefix; `docs/developer/` and `docs/user/` →
   `../`; source from those directories → `../../src/`.
3. **Link to the owner, not a copy.** Point at the section that owns the fact, for example
   `ARCHITECTURE.md#2-high-level-architecture` or `DATA_MODEL.md#25-notebookcell`. Both
   anchors are already used in the tree.
4. **Bidirectional discoveries.** When a module doc adds a link to a sibling, add the
   matching entry to that sibling's related-documents list if one exists.
5. **Anchor safely.** Use a section anchor only if the heading is stable; prefer a section
   number in the link text (`… §3.9`) so a rename is easy to track.
6. **Self-registration.** Every new document gets a numbered row in §2.4 and a layer in §3.1
   in the same change.
7. **No dead relative links.** A link whose target does not exist is a defect, not a
   placeholder; mark intentional future targets with `*(planned)*` and a `[NEEDS REVIEW]`
   line, as `CODE_STANDARDS.md` does.

### 5.2 Verified examples

These lines are copied in shape from files that exist today:

```markdown
<!-- from docs/README.md to a layer document and to source -->
[GNUPLOT_ENGINE.md](developer/GNUPLOT_ENGINE.md)
[GnuplotEngine.h](../src/engine/GnuplotEngine.h)

<!-- from docs/developer/PERSISTENCE.md -->
[Glossary](../GLOSSARY.md)
[`src/app/NotebookSerializer.h`](../../src/app/NotebookSerializer.h)

<!-- from docs/user/TROUBLESHOOTING.md -->
[SMaxPlus User Guide](USER_GUIDE.md)
[BUILDING.md](../developer/BUILDING.md#runtime-tools)

<!-- from docs/GLOSSARY.md -->
[ARCHITECTURE.md](developer/ARCHITECTURE.md#2-high-level-architecture)

<!-- section anchor with punctuation stripped (from docs/developer/CI.md) -->
[TESTING.md §6.2](TESTING.md#62-tool--suite-matrix)
```

---

## 6. Documentation Update Checklist

`AGENTS.md` requires four files to stay current whenever a user-facing feature, setting,
shortcut, or architectural subsystem is added, changed, or removed. The rows below reproduce
that requirement and add the routing this index needs; the normative, expanded version is
[`CODE_STANDARDS.md`](developer/CODE_STANDARDS.md) §4.5, and the change-to-file matrix is
§3.4 of the same file.

| Trigger | Required update | Source of the rule |
| --- | --- | --- |
| User-facing feature, setting, shortcut, or removal | [`../README.md`](../README.md) — feature list, install, quick start | `AGENTS.md` |
| Architectural subsystem or file-map change | [`developer/ARCHITECTURE.md`](developer/ARCHITECTURE.md) — diagram, §3 tree, subsystem section | `AGENTS.md` |
| Dependency, build, test, or installer change | [`developer/BUILDING.md`](developer/BUILDING.md) | `AGENTS.md` |
| In-app help content | [`../src/qml/GuidePage.qml`](../src/qml/GuidePage.qml) — SMaxPlus, Maxima, and Gnuplot guides | `AGENTS.md` |
| New or removed documentation file | §2.4 row, §3.1 layer entry, and this file's related-document links | this index (D7) |
| New term or renamed code spelling | [`GLOSSARY.md`](GLOSSARY.md) first, then code, tests, UI strings, and docs | `AGENTS.md`, glossary §1 |
| Cell/role/undo change | [`developer/DATA_MODEL.md`](developer/DATA_MODEL.md) | `CODE_STANDARDS.md` §4.5 |
| `.smax` format change | [`developer/PERSISTENCE.md`](developer/PERSISTENCE.md) | `CODE_STANDARDS.md` §4.5 |
| Export format or PDF change | [`developer/EXPORT.md`](developer/EXPORT.md) | `CODE_STANDARDS.md` §4.5 |
| Engine change | `MAXIMA_ENGINE.md`, `GNUPLOT_ENGINE.md`, or `LATEX_ENGINE.md` | `CODE_STANDARDS.md` §4.5 |
| Math renderer change | [`developer/MATH_RENDERING.md`](developer/MATH_RENDERING.md) | `CODE_STANDARDS.md` §4.5 |
| Settings key or dock-layout change | [`developer/SETTINGS.md`](developer/SETTINGS.md) | `CODE_STANDARDS.md` §4.5 |
| Workspace/tab/clipboard change | [`developer/WORKSPACE.md`](developer/WORKSPACE.md) | `CODE_STANDARDS.md` §4.5 |
| QML component or shortcut change | [`developer/QML_UI.md`](developer/QML_UI.md) + `GuidePage.qml` | `CODE_STANDARDS.md` §4.5 |
| MCP tool or protocol change | [`developer/MCP.md`](developer/MCP.md) | `CODE_STANDARDS.md` §4.5 |
| Test suite added or renamed | [`developer/TESTING.md`](developer/TESTING.md) + §2.4 sources | `CODE_STANDARDS.md` §4.4 |
| Workflow, packaging, or artifact change | [`developer/CI.md`](developer/CI.md) | `CODE_STANDARDS.md` §4.5 |
| User-visible behavior change | [`user/USER_GUIDE.md`](user/USER_GUIDE.md) and/or [`user/TROUBLESHOOTING.md`](user/TROUBLESHOOTING.md) | this index |

---

## 7. Maintenance Workflow

A short, repeatable path for a documentation change:

1. **Locate the owner.** Find the subsystem in §2.4 and its layer in §3.1. If two documents
   could own a fact, the deeper one wins and the other links to it.
2. **Read the source.** Open the authoritative header, the `.cpp`, and the relevant
   `tests/tst_*.cpp` before editing prose. Do not edit from memory.
3. **Check the baseline.** If `ARCHITECTURE.md` or `BUILDING.md` contradicts the source,
   fix the module document against the source and add an entry to §8 instead of silently
   disagreeing.
4. **Edit in place.** Keep the document's existing heading order and terminology. Add a
   `[NEEDS REVIEW: reason]` marker rather than guessing.
5. **Wire the links.** Add the new section or file to the related-documents lists of its
   neighbors and to §2.4/§3.1. Use the forms in §2.3.
6. **Update the product-facing docs** per §6: `README.md`, `ARCHITECTURE.md`, `BUILDING.md`,
   and `GuidePage.qml` when the change is user-facing.
7. **Verify paths by hand**, because no tool checks them:

   ```bash
   # every documented file must exist
   find docs -name '*.md' | sort
   ```

   Compare that listing with §2.4, then open every link you changed and confirm the target
   file and heading exist. There is no configured Markdown link checker in CI.
8. **Run the project checks when code moved.** Documentation-only edits need no build, but
   changes to `src/main.cpp`, QML, or QML-exposed C++ APIs require the headless test run and
   the offscreen startup smoke test from [`../AGENTS.md`](../AGENTS.md):

   ```bash
   QT_QPA_PLATFORM=offscreen ctest --test-dir build --output-on-failure

   XDG_RUNTIME_DIR=/tmp/xdg-runtime QT_QPA_PLATFORM=offscreen bash -c '
     mkdir -p "$XDG_RUNTIME_DIR" && chmod 700 "$XDG_RUNTIME_DIR"
     timeout 3 ./build/smaxplus
     test $? -eq 124
   '
   ```

   Both commands are the ones defined in
   [`developer/BUILDING.md`](developer/BUILDING.md); the expected suite count is 26
   ([`developer/TESTING.md`](developer/TESTING.md)).

---

## 8. Known Baseline Drift

These are verified mismatches between the current prose and the tree. They are recorded here
so the module documents can reference them without editing the baseline files in this
change. Nothing in this section has been applied to `ARCHITECTURE.md` or `BUILDING.md`.

| # | Baseline claim | Verified reality | Evidence | Status |
| ---: | --- | --- | --- | --- |
| 1 | `ARCHITECTURE.md` §8: “Run all eleven QtTest suites” and an 11-row table | **26** suites are registered; `tst_plottoolbar`, `tst_luasyntaxchecker`, and `tst_luacellfiles` are among the later additions | [`tests/CMakeLists.txt`](../tests/CMakeLists.txt) lines 7–22, [`tst_plottoolbar.cpp`](../tests/tst_plottoolbar.cpp) | `[NEEDS REVIEW: update ARCHITECTURE.md §8 to 12 entries; not changed in this task.]` |
| 2 | `ARCHITECTURE.md` §9: “execute all 9 CTest suites” | 26 CTest tests exist; workflows run `ctest` over whatever is registered | [`tests/CMakeLists.txt`](../tests/CMakeLists.txt), [`developer/TESTING.md`](developer/TESTING.md) §3.1, [`developer/CI.md`](developer/CI.md) §5 | `[NEEDS REVIEW: reconcile the §9 count or remove the hard-coded number.]` |
| 3 | `ARCHITECTURE.md` §3 tree lists 11 `tests/tst_*.cpp` files | `tests/tst_plottoolbar.cpp` exists and is registered with `SMAXPLUS_QML_DIR` | [`tests/CMakeLists.txt`](../tests/CMakeLists.txt) lines 19–22 | `[NEEDS REVIEW: add tst_plottoolbar.cpp to the repository tree.]` |
| 4 | `ARCHITECTURE.md` §3 tree lists QML files without `EditorFocus.js` | `src/qml/EditorFocus.js` exists and is part of `SMAX_QML_FILES` | [`CMakeLists.txt`](../CMakeLists.txt) line 135, [`developer/QML_UI.md`](developer/QML_UI.md) §10.3 | `[NEEDS REVIEW: add EditorFocus.js to the §3 tree.]` |
| 5 | `ARCHITECTURE.md` §4.7: PDF is generated “via `QPrinter` + `QTextDocument`” | The PDF path uses `QPdfWriter` with `QPageSize(QPageSize::A4)` plus `QTextDocument` | [`src/app/NotebookExporter.cpp`](../src/app/NotebookExporter.cpp) includes `<QPdfWriter>` (line 17) and constructs `QPdfWriter pdfWriter(filePath)` (line 1700) | `[NEEDS REVIEW: correct the writer class in ARCHITECTURE.md §4.7.]` |
| 6 | `ARCHITECTURE.md` §3 tree shows only `ARCHITECTURE.md` and `BUILDING.md` under `docs/` | `docs/` now holds this index, `GLOSSARY.md`, 18 developer documents, and 2 user documents | `docs/` tree, §2.4 above | `[NEEDS REVIEW: refresh the §3 docs/ tree.]` |
| 7 | `CODE_STANDARDS.md` calls `TESTING.md` “planned; not present” in its header, §3.5, §4.4, §7, and §8 | `docs/developer/TESTING.md` exists and is linked from this index | [`developer/CODE_STANDARDS.md`](developer/CODE_STANDARDS.md) lines 16, 455, 559, 799, 813 | `[NEEDS REVIEW: update the planned/absent wording.]` |
| 8 | `TESTING.md` says `CI.md` “is referenced as planned but is absent” | `docs/developer/CI.md` exists and is registered above | [`developer/TESTING.md`](developer/TESTING.md) lines 48, 918, 928 | `[NEEDS REVIEW: fix the CI.md references.]` |
| 9 | `SETTINGS.md` marks `[MCP.md](MCP.md)` as *(planned)* | `docs/developer/MCP.md` exists | [`developer/SETTINGS.md`](developer/SETTINGS.md) lines 14, 846 | `[NEEDS REVIEW: drop the planned marker.]` |
| 10 | `BUILDING.md` mentions “plot toolbar tests” without naming the suite | The suite is `tst_plottoolbar` | [`developer/BUILDING.md`](developer/BUILDING.md) line 39, [`tests/CMakeLists.txt`](../tests/CMakeLists.txt) line 19 | `[NEEDS REVIEW: name or link the suite.]` |
| 11 | `GLOSSARY.md` §15 related documents lists four targets only | The glossary is the vocabulary authority for all 19 documents here, but it does not link this index or the module docs | [`GLOSSARY.md`](GLOSSARY.md) §15 | `[NEEDS REVIEW: decide whether the glossary should link this index.]` |

Workflow-level discrepancies (artifact actions, retention, concurrency, smoke-test coverage)
are already tabulated in [`developer/CI.md`](developer/CI.md) §5; suite-level observations are
in [`developer/TESTING.md`](developer/TESTING.md) §10. Do not duplicate those tables here.

---

## 9. Verified Usage Example — Index Walkthrough

> **Label:** index walkthrough, not a program. It verifies that the links, headings, and
> source references used throughout this document resolve in the current tree.

Goal: go from this index to the Gnuplot subsystem and then to the code that implements it.

1. **Start at the map.** In §2.4 find the row for the Gnuplot engine; its link is
   [`developer/GNUPLOT_ENGINE.md`](developer/GNUPLOT_ENGINE.md).
2. **Land on the module document.** `GNUPLOT_ENGINE.md` §2.1 is titled
   “`GnuplotEngine` (class declaration)” and shows the class together with the
   `GnuplotTheme`/`MaximaPlotMetadata` value types. Its §11 is the verified usage example and
   its §12 is the source index.
3. **Follow the source index.** §12 links
   [`src/engine/GnuplotEngine.h`](../src/engine/GnuplotEngine.h), which is the authoritative
   header for the class.
4. **Confirm the declaration.** In that header (current tree), `struct GnuplotTheme` starts
   at line 12, `struct MaximaPlotMetadata` at line 23, and
   `class GnuplotEngine : public QObject` at line 46. This is the same class whose API the
   module document documents.
5. **Return via the baseline.** `GNUPLOT_ENGINE.md` links back to
   [`ARCHITECTURE.md` §4.5](developer/ARCHITECTURE.md#45-gnuplot-rendering-engine-gnuplotengine),
   the subsystem summary that owns the overview.

A parallel user-facing path, also verified: this index → [`user/USER_GUIDE.md`](user/USER_GUIDE.md)
→ [`user/TROUBLESHOOTING.md`](user/TROUBLESHOOTING.md) (which opens with a link back to
`USER_GUIDE.md`).

If any step fails — a missing file, a renamed heading, a moved header — treat it as a defect
under §7 and fix the link in the same change.

---

## 10. Related Documents

- [`../README.md`](../README.md) — user-facing overview, installation, features, MCP setup.
- [`../CONTRIBUTING.md`](../CONTRIBUTING.md) — contribution workflow and project guidelines.
- [`../AGENTS.md`](../AGENTS.md) — agent rules, verification commands, documentation checklist.
- [`GLOSSARY.md`](GLOSSARY.md) — canonical vocabulary for every document listed here.
- [`developer/ARCHITECTURE.md`](developer/ARCHITECTURE.md) — baseline architecture, file map, CI summary.
- [`developer/BUILDING.md`](developer/BUILDING.md) — baseline build, test, and installer instructions.
- [`developer/CODE_STANDARDS.md`](developer/CODE_STANDARDS.md) — normative conventions and the full update checklist.
- [`../src/qml/GuidePage.qml`](../src/qml/GuidePage.qml) — in-app guides that mirror the user documentation.
