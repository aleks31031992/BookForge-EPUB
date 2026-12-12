# Architecture (0.2)

```text
Qt Widgets MainWindow
  Book tree    | XHTML WYSIWYG (WebEngine) | Properties
       |
       +-- immutable private EPUB snapshot
       +-- per-chapter XHTML drafts
       +-- BookPage + bookforge://book/... manifest-only scheme
       |     off-the-record profile, no book scripts or external requests
       |     visual_editor.js in ApplicationWorld
       +-- EpubArchive: validate -> stage -> verify -> atomic save
```

## Editing

The central area edits the actual XHTML DOM rather than converting chapters to a
different rich-text document format. Images, relative links, CSS, namespaces,
IDs, and semantic elements are preserved where untouched by edit commands.
Only changed chapters are serialized. The original chapter's bytes are retained
if it was only opened/read. Runtime editor decorations and contenteditable
attributes are removed on export (pre-existing values are restored). Undo/redo
are bounded per chapter and reset when it is reopened.

The visual toolbar provides native Chromium formatting commands, paragraph
properties, hyperlink editing, and explicit table operations. Table structure
operations use a logical grid with rowspan/colspan; malformed/nonrectangular
layouts and columns with explicit colgroups may be refused instead of corrupted.
Some native formatting operations can normalize the edited markup.

## Security

The private profile disables MainWorld JavaScript, remote/local disk resource
access, navigation, popups, permissions and downloads. A request interceptor
permits only passive requests within the custom book scheme or embedded data
images. The scheme serves only declared local manifest members and applies CSP;
it never extracts arbitrary files or makes requests to external servers. The
editor script is trusted application code in ApplicationWorld, with no network
access. Book scripts remain as inert source content but are not executed.

## Save

Opening copies the ZIP to a private temporary snapshot. Selecting another chapter
captures and validates only changed XHTML; drafts stay in memory. The first save
offers a new EPUB filename by default. Saving stages a copy of the snapshot,
replaces edited XHTML entries using libzip, checks the EPUB mimetype and package
structure, validates edited chapters and compares the raw compressed byte
streams and metadata of every unmodified member. If validation fails, saving
is rejected. QSaveFile atomically commits a validated output, with direct-write
fallback disabled. Signed EPUB editing and encrypted chapter editing are refused.
No claim is made that the output ZIP as a whole, or each local ZIP header, is
byte-identical. Full EPUBCheck validation is not yet integrated.

## Limitations / next stages

- Current WYSIWYG supports well-formed XHTML chapters (16 MiB per chapter).
- Existing local CSS is rendered; formatting writes local CSS declarations or
  native XHTML elements. A global visual stylesheet manager is still planned.
- Clipboard paste is plain text; external linked media, scripts, DRM and
  malformed XHTML are not editable/rendered as active content.
- Advanced EPUB editing (resource creation, chapter restructuring, navigation
  regeneration, metadata changes, scripting, AI Hub) is not yet implemented.
- Renderer termination blocks saving rather than silently discarding current
  chapter changes. Drafts are session-only; crash recovery is planned.
