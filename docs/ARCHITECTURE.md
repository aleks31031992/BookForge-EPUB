# Architecture

```text
Qt Widgets UI
  MainWindow (docks: Book Tree | Editor/Preview | Properties)
       |
       +-- EpubArchive (read-only package access)
              +-- ZIP central directory via libzip
              +-- META-INF/container.xml -> package document path
              +-- OPF package -> metadata, manifest, spine
```

## MVP boundaries

The current archive service opens an EPUB in read-only mode. It never extracts package members. The package document path from `container.xml` is normalized and rejected if it escapes the archive namespace. Metadata reads are capped to avoid unbounded allocation. The UI shows the spine in reading order and package resource references in a tree. This early parser has not yet been validated against a fixture corpus.

Editing and saving are deliberately not wired yet. The future document model should keep the source archive immutable and track dirty members independently. Save should write to a temporary file beside the destination, copy untouched compressed ZIP members without decoding/re-encoding when the ZIP library permits it, validate the result, then atomically replace the destination. If raw compressed-copy preservation cannot be guaranteed for a source archive, the UI must say so before saving. A failed operation must leave the original intact.

## Planned modules

- `editor/`: semantic edit commands and dirty-resource tracking.
- `preview/`: isolated rendering with external network/file access disabled.
- `styles/`: visual CSS declarations editor with source view.
- `ai/`: provider interface and explicit network connections (Ollama LAN, user-configured APIs).

These are architectural directions only; they are not implemented in the current scaffold.

