# 04 — WasmKernelBridge (EM_JS worker glue)

## The integration problem

The Maxima port is not a C++ library you link. It is an Emscripten module
(`maxima.js` + `maxima.wasm`) designed to run in a **Web Worker**, driven by a
hand-rolled SharedArrayBuffer protocol. A Qt-for-wasm app runs as its own
Emscripten module. Nobody has proven the combination — **this is the Phase 1
gate**, and the failure modes are nasty (two Emscripten runtimes in one JS
context, memory ownership across the SAB boundary, `Atomics.wait` semantics).

## The port's worker protocol (verified from `wasm/maxima_thread.js`)

- The worker receives `[mutexSharedArrayBuffer, inputBuffer, inputBufferSizeBuffer]`
  via `onmessage`.
- **Input:** main thread writes chars into the SAB; worker's `readChar` reads
  them, and when exhausted sets `mutex[0] = 0`, posts `waitingForInput`, and
  blocks in `Atomics.wait` — the worker blocks, never the UI thread.
- **Output:** worker posts `output` messages (per-char or `writeBaseString`
  batches).
- **Structured results:** `displayOutput` with `[label_plain, label_TeX,
  result_plain, result_TeX]` — this is the rich cell result, no scraping needed.
  `displaySVG` with the SVG string read from the worker FS (plots).
- **Interrupt:** `checkForInterrupt` message; main thread can set the input
  buffer and wake the worker.
- All heavy FASL modules and the share tree lazy-load via
  `FS.createLazyFile` (`share_files.js`, imported at worker pre-init).

## Bridge design (described, not coded)

`WasmKernelBridge : KernelBackend` uses `EM_JS` to:

1. **Spawn the worker** (`new Worker("maxima_thread.js")`) and send it the SAB
   triple. The SAB must be allocated with shared memory (`Atomics`/`SharedArrayBuffer`)
   — available because the page is cross-origin isolated (02-toolchain.md).
2. **Feed input:** write the eval command (built by the shared
   `buildEvalCommand`) into the SAB, bump the size, and `Atomics.notify` —
   mirroring what the port's own HTML frontend does.
3. **Pump messages into Qt:** each worker `onmessage` is forwarded to C++ via a
   queued `QMetaObject::invokeMethod` (or an event-fd-style trick) so slots run
   on the Qt main thread without blocking it. Message types map to bridge slots:
   `output` → text accumulation; `displayOutput` → result enrichment; `displaySVG`
   → plot payload; `waitingForInput` → status text / interactive-prompt handling;
   `checkForInterrupt` → interrupt request.
4. **Result assembly:** accumulated streamed text is parsed with the shared
   `parseEvalBlock`/marker helpers (identical to desktop), then enriched with
   the structured `displayOutput` TeX/plain fields. Mapping table in
   03-kernel-backend.md.
5. **Interrupt:** bridge `interrupt()` writes into the SAB and notifies, exactly
   like the port's frontend interrupt path.
6. **Timeout:** C++ timer; on fire, post interrupt + fail the pending request
   (desktop parity). Policy for the worker's `waitingForInput` (interactive
   prompts from Maxima, e.g. `describe()` queries) needs a decision — surface as
   a prompt in the UI, or auto-answer; decide in Phase 3.

## Known integration details

- **Origin-root paths:** the worker hardcodes `location.origin + "/maxima.js"`
  and `/share_files.js`. Options: serve Maxima assets at the origin root, or
  patch `maxima_thread.js` in the vendored copy to accept a base URL (preferred;
  small, reviewable patch — keep it in a `vendor/patches/` dir with a note to
  re-apply on re-pin).
- **Memory ownership:** SAB is allocated in the Qt app's JS context and handed
  to the worker; strings crossing the boundary are UTF-32 code points per the
  port's protocol (`String.fromCodePoint`). The bridge must encode/decode
  QString ↔ code-point arrays correctly; test with non-ASCII early.
- **Single Emscripten runtime:** the Qt app's `app.js` and the worker's
  `maxima.js` are separate module instances in separate contexts — they must
  never share globals. `EM_JS` code lives in the app context only.
- **COOP/COEP:** mandatory (SAB). If headers are missing, `SharedArrayBuffer`
  is undefined and the bridge must fail loudly with a clear error, not hang.

## Phase 1 spike definition (the gate)

Minimal Qt wasm app (hello-world QML) + this bridge + vendored Maxima artifacts,
served locally with headers. Success = `1+1` evaluates, `displayOutput` result
renders in the UI, interrupt works. **Failure = project stop or replan.**
Then measure cold start, memory, first paint on mid-range hardware.
