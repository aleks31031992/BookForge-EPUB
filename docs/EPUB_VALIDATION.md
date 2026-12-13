# EPUB validation

Sigil upstream does not embed a validator in the editor core. It exposes a validation-plugin interface. The official Sigil-Ebook/flightcrew repository is a separate archived native C++ validator under GPL-3.0-or-later. Current Sigil documentation also supports EPUBCheck through a plugin. BookForge keeps validation optional and read-only.

Run `python tools/epub_validate.py book.epub` or add `--json`. Set `BOOKFORGE_EPUB_VALIDATOR` to a FlightCrew or EPUBCheck executable for an additional external pass. The adapter never downloads or executes a binary. EPUBCheck is Java-based and requires a compatible JRE. FlightCrew is native and can be packaged separately on Windows x64 after a license and binary audit. Built-in checks use only the Python standard library and work on Windows x64.

Diagnostics use error, warning, and info levels with EPUB member and line locations. They do not rewrite the source EPUB.

The v017 investigation remains conservative. Negative viewport widths and `ul` inside `p` are reported, while font-face declarations are warnings until package references are confirmed. No font member is deleted automatically.
