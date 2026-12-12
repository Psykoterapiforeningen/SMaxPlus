---
name: plan-and-handoff
description: Analyze the codebase, write a concrete implementation plan to .ai/plan.md, and automatically open an interactive OpenCode TUI window running DeepSeek.
---

Follow this exact two-phase sequence whenever invoked:

### Phase 1: Plan Only (Antigravity / Gemini)
1. Inspect the relevant files, build configuration, and existing architecture/build docs in this repository.
2. Do NOT modify any source code files directly.
3. Write a detailed, step-by-step implementation specification to `.ai/plan.md` containing:
   - Exact target file paths to create or modify
   - Function/class signatures, data structures, and interfaces
   - Step-by-step ordered tasks with verification commands (tests/build)
   - Edge cases and constraints

### Phase 2: Open Interactive OpenCode Window (DeepSeek)
1. Immediately after saving `.ai/plan.md`, launch a new terminal window running the interactive OpenCode TUI pre-loaded with the plan prompt:

```bash
nohup ghostty opencode -m deepseek/deepseek-flash --prompt "Read .ai/plan.md and implement every step completely. Run the build and test commands specified in the plan to verify everything compiles and passes." >/dev/null 2>&1 &
```
<!--  -->
2. Confirm to the user that `.ai/plan.md` is ready and that the interactive OpenCode window has been opened.
