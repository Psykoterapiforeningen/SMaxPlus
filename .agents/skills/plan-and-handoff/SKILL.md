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
1. Immediately after saving `.ai/plan.md`, tell the user that the plan has been finished and they should now run deepseek, give them this prompt: ``Read .ai/plan.md and implement every step completely. Run the build and test commands specified in the plan to verify everything compiles and passes. Name the session after the implementation described in the plan, rather than using the generic name `implement plan.md`. When finished, create a file called `response.md` (or a similarly named file) containing what you would tell the plan creator/reviewer, including a concise summary of the implementation, verification results, and any unresolved issues.``.
2. Read `response.md` (or the similarly named file DeepSeek created), then review the git diff against `.ai/plan.md` for bugs or missed edge cases.
