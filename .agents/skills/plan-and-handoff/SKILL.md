---
name: plan-and-handoff
description: Analyze the codebase, write a concrete implementation plan to .ai/plan.md, and automatically hand off execution to DeepSeek via OpenCode CLI.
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

### Phase 2: Automatic Handoff (DeepSeek via OpenCode)
1. Immediately after saving `.ai/plan.md`, run the following shell command using your terminal tool:
```
bash
opencode run -m deepseek/deepseek-flash "Read .ai/plan.md and implement every step completely. Run the build and test commands specified in the plan to verify everything compiles and passes."
```
2. Once the command completes, run `git status` and `git diff --stat` and summarize what DeepSeek changed.
3. Review git diff against .ai/plan.md for bugs or missed edge cases.
