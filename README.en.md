# BookForge EPUB

Free desktop visual EPUB editor for Windows x64 and Linux x64, built with C++20 and Qt 6. [Russian](README.md)

## 0.4.0 — book tools

Persistent recent books, protected OPF Dublin Core metadata editing, a graphical CSS rules dock, current-file and book-wide PCRE2 find/replace in visual text or source code, and About/optional daily GitHub Releases update checks. Tested version tags publish a versioned Windows installer. Preview builds do not create releases. Complex CSS remains available in the source editor; cross-file replacement reloads the active chapter.

## Version 0.3.0 — editor workspace

- F4 switches a syntax-highlighted source dock. Apply validated XHTML edits or CSS changes; visual editing pauses while editing source to avoid conflicts.
- Internal hyperlinks navigate across chapters and anchors. External links remain blocked.
- Persistent light/dark/system theme, optional dark editor canvas, grouped icon toolbars, settings and original app icon.
- Rectangular table cell selection (drag, Ctrl-click, Shift-click), scoped formatting and plain TSV copy/paste.
- Horizontal rules, heading outline, chapter text replacement and Google Sans local preview fonts (Windows installer; no font embedding in EPUB yet).

## Visual editing

Open a book, choose a chapter in the tree and edit the XHTML directly in the central visual editor. Local EPUB styles and images are rendered without network access.

- Bold, italic, underline, strike-through, subscript/superscript, text and highlight colors, chapter/paragraph background, font and size.
- Headings, quotes, lists, alignment, indentation, spacing, hyperlinks, chapter search, zoom and undo/redo.
- Visual table editing: insert/delete tables, rows/columns, merge adjacent cells, split, toggle header cells, background, vertical alignment, padding and border.
- Session drafts across chapter navigation; Ctrl+S offers a separate edited EPUB on first save. Changed XHTML is validated and untouched ZIP members' raw compressed bytes are verified before atomic replacement.

Development software: use copies until the installer is verified. Valid XHTML chapters up to 16 MiB are supported. Some complex table layouts cannot be structurally edited. Edited markup may be normalized. Signed EPUBs and encrypted chapters cannot be edited/saved; DRM, global visual stylesheet designer, structural/metadata editing, resource insertion, formatted paste, scripting and AI Hub remain future work.

## Build

CMake 3.25+, C++20, Qt 6.8+ with **WebEngine Widgets**, libzip 1.10+.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

See [Windows installer](docs/WINDOWS_BUILD.md), [architecture](docs/ARCHITECTURE.md) and [technology](docs/TECHNOLOGY.md).

GNU GPL v3.0. [LICENSE](LICENSE).
