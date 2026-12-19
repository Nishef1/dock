# Dock repository instructions

These rules apply to every file in this repository.

- Never write or add comments in any file, including source code, headers, tests, scripts, build files, workflows, and configuration. Do not copy existing comments into new or relocated code. Use clear names and structure to explain intent. Put necessary explanations in repository documentation, not in comments.
- Keep one implementation for each shared behavior. Search the repository before adding code; reuse the existing implementation or consolidate genuine duplicates. Do not copy logic or fork nearly identical paths.
- Prefer existing files and modules. Keep related code and assets together, and remove redundant copies and obsolete paths once their references are updated. Keep separate responsibilities separate; do not merge unrelated files just to reduce the file count.
- Keep one shared text-rendering and font-selection path for Persian and English across Dock, the top bar, and settings. Preserve user-selected fonts and avoid duplicate font files or temporary font files.
- Prefer the smallest change that fixes the root cause. Preserve existing behavior and preferences unless the user asks to change them. Do not add background work, dependencies, or caching to mask a problem.
- Keep runtime cost, memory use, and startup latency low. Test the affected behavior and measure performance when claiming an improvement. Distinguish local checks from Windows results.
- Work on `main` only. Do not create a new branch unless the user changes this instruction.
