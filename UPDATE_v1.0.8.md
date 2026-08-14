# Otter Framework v1.0.8 Update

## Project1 Reusable Components

- Added `app/OtterTextDocument.h`: line-based document model with selections,
  merged undo/redo, find/replace, word statistics, and outline extraction.
- Added `app/OtterTextInput.h`, `OtterTextLayout.h`, and `OtterTextFileIO.h`:
  CJK-aware input rules, line-break/layout caching, and Windows text file I/O.
- Added `app/OtterDocumentEditor.h` with its theme/DPI helpers: a layer-based
  document editor supporting visible-line rendering, selection, search,
  scrolling, keyboard input, and inline IME composition.
- Added `app/OtterOpenAIResponses.h`: optional Windows/WinHTTP Responses API
  client with JSON, SSE, function tools, structured output, and caching.

## Window Input APIs

- `otterwindow` now exposes DPI change, Escape, key/character interception,
  and Alt-hotkey callbacks without requiring `WNDPROC` subclassing.
- Added inline IME callbacks (`on_ime_composition`, `on_ime_result`,
  `on_ime_end`, `on_ime_inline_enabled`) plus `cancel_ime_composition()`.
  The system composition string is suppressed only while inline IME is active;
  normal IME behavior remains unchanged otherwise.

## Tests

- Added framework regressions migrated from Project1 for document operations,
  CJK input, layout, document editor construction, OpenAI Responses behavior,
  and IME target-span/API coverage.
- Extended `tests/run_tests.sh` with the `extensions` target.

## Installer Package

- Rebuilt `OtterFrameworkInstaller.exe` with the v1.0.8 headers, extension
  tests, AI skill, and this update log.
- The installer now derives its displayed update-log version from the latest
  `UPDATE_v*.md` file instead of showing a stale hard-coded version.

LarkBook-specific novel data, world-building panels, RAG, and AI UI remain in
`Project1`; this release moves only reusable framework capabilities.
