# BookForge EPUB

**BookForge EPUB** is a free, cross-platform desktop EPUB editor for Windows x64 and Linux x64. The project is at an early development stage.

## Status

The initial scaffold provides a desktop layout with a book tree, a central preview/editing area, and a properties panel. It can read an EPUB ZIP container and inspect `container.xml`, the OPF manifest, and spine.

Content editing, XHTML/CSS rendering, saving, the visual CSS builder, and AI Hub are **not implemented**. No build or installer has been verified. Do not use this scaffold to edit your only copy of a book.

## Project goals

- Edit the original EPUB as a package of resources.
- Provide a familiar layout: book tree, visual editor, preview, and properties panel.
- Add focused tools for text, tables, formulas, and other elements, plus a graphical CSS builder.
- Plan an optional AI Hub for LAN Ollama and API providers.
- Start with a safe MVP: inspect EPUBs and save while preserving untouched resources byte-for-byte.

## Technology

- C++20 and Qt 6 Widgets for a shared native desktop UI.
- libzip to read ZIP packages without extracting files to arbitrary paths.
- Qt Core XML stream reader for EPUB XML.
- CMake as the build system.

The stack was selected for GPL-3.0 compatibility: Qt is available under GPLv3, and libzip is BSD-3-Clause, which is GPLv3-compatible. See [docs/TECHNOLOGY.md](docs/TECHNOLOGY.md) for checked versions and sources. Exact build options and third-party components still need an audit before release.

## Build

Requirements: CMake 3.25+, a C++20 compiler, Qt 6.8+ (the current Qt 6.12 LTS line is recommended), and libzip 1.10+ with its CMake package config.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
```

The build has not been verified in the current workspace: CMake, a C++ compiler, and the Qt SDK were not found.

A Windows x64 installer is configured through GitHub Actions; see [the instructions](docs/WINDOWS_BUILD.md). The installer will contain the early application scaffold, not a finished editor.

## Project layout

```text
src/
  app/       main window and dock layout
  epub/      container reading and EPUB structure analysis
  editor/    planned editing model and commands
  preview/   planned safe XHTML/CSS preview
  ai/        planned AI Hub provider interface
  styles/    planned visual CSS editor
```

Only `app/` and `epub/` exist today; the other areas describe future work, not implemented features.

## License

GNU General Public License v3.0. See [LICENSE](LICENSE).

## Contributing

Please open an issue before proposing a change. Build and automated CI checks will be added after a verifiable environment is available.

