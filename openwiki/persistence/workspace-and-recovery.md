---
title: Notebook Persistence, Workspace Files, and Recovery
type: "Reference"
openwiki_generated: true
verified:
  - by: openwiki/0.9.0
    at: 2026-12-16T10:12:01.383Z
sources:
  - id: openwiki-source-421e7c030f5b9b5ab2a8ad30
    resource: repo://src/app/NotebookDocument.cpp
  - id: openwiki-source-4219900ed545bbb5d82d1816
    resource: repo://src/app/NotebookRecovery.cpp
  - id: openwiki-source-9ddc2486cc06acd4effb897f
    resource: repo://src/app/NotebookSerializer.cpp
  - id: openwiki-source-eadc21ac16c630d1d1e28fae
    resource: repo://src/app/WorkspaceManager.cpp
  - id: openwiki-source-7882d7ba9329fda84c991a16
    resource: repo://tests/tst_notebookio.cpp
  - id: openwiki-source-ac593fc486e33b60d310d4c1
    resource: repo://tests/tst_recovery.cpp
generated: { by: "pi", at: "2026-12-16T10:12:01.383Z" }
---

Notebook files use the `.smax` JSON format, version 2, identified by `"format": "dk.insanitysmp.smaxplus.notebook"`. `NotebookSerializer` converts between `SerializedNotebook` values and this on-disk schema, while `WorkspaceManager` owns open documents, hash-checked saves, Save As path changes, and recovery integration.

## On-Disk Schema and Runtime-Only State

A notebook object contains `title` and `version: 2`, plus optional top-level fields when non-default or non-empty: `format`, `activePageId`, `latexPreamble`, `exportOptions`, `sliders`, and `sliderAutoRecalculate`. Pages are stored in `pages` with stable `id`, `title`, and `cells`; each cell has `id`, `type`, `input`, optional `title`, `outdated`, and `collapsed`. Type-specific fields include:

- Math: `executionCount`, `outputLatex`, `outputLinear`, `output2D`, `errorMessage`, `outputViewMode`, and optional captured plot script/config, plot collapse state, and custom fields.
- Plot: `plot` spec, collapse state, bound Math cell ID/auto-update/script, and custom fields.
- Image: an `image` object with `embedded`, optional `mimeType`, `dataBase64`, relative or absolute `filePath`, `caption`, `widthPercent`, and non-center `alignment`.
- Lua: `executionCount`, `luaOutput`, `luaHasValue`, and `errorMessage`.

Markdown and LaTeX cells only persist their input and common metadata; runtime-only state such as busy flags, editing state, image previews/errors, and tool output widgets is rebuilt on load rather than serialized. Persisted values include exported notebook options (`math2dAsLatex`, `pdfCellFrames`, `texNumberedHeadings`), slider configuration, and all page/cell content.

Serialization streams JSON directly to a `QIODevice` rather than building one large JSON tree. Embedded image bytes are base64-encoded in 48 KiB blocks, so `toJson` and `saveToFile` produce byte-identical output for the same notebook and large images do not require an additional full-size JSON/base64 copy. Empty cell and page arrays remain present as `[]`.

## Loading, Compatibility, and Validation

`fromJson` requires a JSON object with either a `pages` array or a legacy top-level `cells` array; missing or non-array values are rejected with an error. Invalid JSON, non-object roots, non-array `pages`, pages without a `cells` array, and objects with neither `pages` nor `cells` fail. Empty `pages` and empty `cells` are valid and always produce at least one page.

Missing or duplicate page IDs are replaced with new UUIDs, empty page titles become `Page N`, and missing/empty cell IDs become UUIDs. If `activePageId` does not match a loaded page, the first page becomes active. A legacy version-1 notebook with top-level `cells` loads as a single page titled `Page 1` with a generated ID and that ID as the active page. The loader does not reject unknown future version numbers solely by version; it relies on the presence of `pages`/`cells` and otherwise parses known fields with defaults. Unknown cell types fall back to the default cell type, and non-object array entries are skipped.

`loadFromFile` reads the complete file, parses it, and optionally returns the SHA-256 of the loaded bytes when `fileHash` is requested. Errors from missing/unreadable files, JSON parse errors, and schema validation are returned to callers and shown as workspace notifications.

## Workspace Open, Save, and Save As

`WorkspaceManager::openNotebookFile` loads through `NotebookSerializer`, records the source hash in `m_fileHashes`, creates a `NotebookDocument` with the loaded title/preamble/export options/sliders/pages, clears undo history, refreshes image and LaTeX rendering, and makes it current. An empty path or load failure leaves the workspace unchanged and reports the error. `saveDocumentAs` appends `.smax` when the URL lacks it.

Before writing a new or existing destination, `saveNotebook` validates that the target is not inside the recovery directory. On a regular save, the previously loaded SHA-256 is passed to `saveToFile`; immediately before `QSaveFile::commit()`, the serializer re-hashes the original file and refuses to overwrite it if the bytes changed, returning an error that tells the user to use Save As. Writes use `QSaveFile`, so a failed write or directory failure leaves the original untouched and cancels the temporary file. Only after a successful commit does `WorkspaceManager` update the stored hash, dirty flag, and—for a path change—the document path.

For Save As to another directory, linked image paths are rewritten relative to the new notebook location in both the saved snapshot and the in-memory document. The conversion resolves the old stored path against the old notebook directory, computes a path relative to the new directory, and applies `setFilePath()` only after the save succeeds. A failed Save As therefore leaves the title, path, dirty state, and linked image paths unchanged. If the target is in another directory, relative paths can change (for example `fig.png` becomes `../fig.png`).

## Linked and Embedded Images

`NotebookDocument::loadImageSpecFromFile` supports PNG, JPEG, SVG, WebP, GIF, and BMP. Embedded images read and validate the complete file and keep `data`; linked images only validate file access/decodability and store an empty `data`. Stored paths are cleaned; relative linked paths resolve against the notebook's directory, and a notebook without a file path stores an absolute path. When a saved notebook moves, `setFilePath()` rebases linked paths relative to the new location. Missing linked files refresh to an image error and empty preview without crashing. Recovery snapshots convert relative linked paths to absolute paths using the source notebook path (or earlier preview source for an unsaved recovered copy) so links remain resolvable when adopted.

## Recovery Lifecycle

`NotebookRecovery` is started with a directory and `AppSettings`; it scans `draft-*.smax` files, ordered by modification time, and locks each candidate with a sibling `<draft>.smax.lock`. Locks use `staleLockTime(0)`, so a live app holding a recovery file for days remains protected, while a lock whose owner has exited is reclaimable. Files locked by another running instance are hidden from `entries()`. Each visible entry carries a compact preview (`title`, original `source`, cell `count`, `pageCount`) plus the file modification time. Previews are read from the first JSON lines rather than decoding embedded image data.

The autosave timer uses `AutosaveSeconds`; zero disables autosave and clears pending work. Dirty tracking is attached to content, title, preamble, export options, and slider changes. Only dirty documents are written; clean documents remove their recovery copy. Each notebook has at most one draft, named `draft-<uuid>.smax`, and snapshots are serialized one at a time on a worker thread immediately before dispatch, avoiding a queue of large image snapshots.

Recovery writes are atomic via `QSaveFile` with owner-only permissions on Unix. A recovery snapshot contains the normal notebook plus a small `recovery` preview object (`title` truncated to 256 characters, source truncated to 4096). A successful save replaces the draft in place. A document's draft is retired when it becomes clean, when the document is closed, or after `finishRecovery()` on confirmed application exit; deletion waits for any in-flight replacement to complete. A crash or unconfirmed exit leaves dirty drafts behind. Write failures requeue the document and emit an error notification.

`recoverNotebook(index)` loads a draft; corrupt data keeps the file in place, leaves it listed, and shows an error rather than silently deleting it. `discardRecovery(index)` is the explicit destructive action. Recovered notebooks have no save path, remain dirty, are marked recovered, require LaTeX trust again, and must be saved with Save As. They remain owned by the recovery tracker until saved or discarded. If a recovered document is edited again, crashes, and is recovered again, its source path is preserved for linked images.

## File-Change and Failure Safety

The persisted hash is the bridge between open documents and external edits: another process may save the same file, and the hash check detects the difference before commit. If the original file disappeared, the save also fails rather than silently recreating it. Save As rolls back all in-memory path/title/image changes on failure, and a successful save clears the dirty state and removes any recovery copy once notified. Opening a notebook always establishes an undo baseline, marks it clean, and records the on-disk hash.

## Tests

`tests/tst_notebookio.cpp` covers streamed-save byte equality, multi-page and legacy v1 loading, JSON validation (non-object roots, missing/non-array cells/pages, empty inputs), Lua/title round trips, image serialization and exports, linked-image path rebasing, missing linked-file errors, title preservation, Save As rollback, atomic save behavior, external change detection, notifications, and workspace helpers.

`tests/tst_recovery.cpp` covers real crashed-process recovery (including Unix file permissions), repeated crashes of unsaved notebooks, draft locking by a second live instance, keeping the original saved notebook and linked images intact while a recovery draft exists, multi-page round trips, clean/closed tabs removing drafts, corrupt drafts requiring explicit discard, external changes requiring a new save destination, failed calculations preserving previous output, and autosave interval/failure retry behavior.
