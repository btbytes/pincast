# Changelog

All notable changes to this project will be documented in this file.

## [0.1.2] - 2026-12-31

### Changed
- Previewable file entries (Markdown, CSV/TSV, JSON, and code/text) now link the filename to the preview page (`?file=<fid>&preview=1`) and change the secondary link (`MD`/`Table`/`JSON`/`View`) to a `Download` link (`?file=<fid>`).

## [0.1.1] - 2026-12-30

### Changed
- Increased base font size across the main, file preview, and `/help` pages from `15px` (`12px–24px`) to `16pt` minimum (`16pt–28pt`), scaling secondary UI elements in `pt` and updating mobile input font sizes to `16pt`.

## [0.1.0] - 2026-12-30

### Added
- Static C++23 CGI pastebin (`pastebin.cgi`) compiled with FTLC and statically linked SQLite 3.55.0 with FTS5 prefix search.
- Mobile-first web UI with dark/light mode toggle, adjustable font size (`A-`/`A+`), keyboard shortcuts (`/`, `n`, `Ctrl/Cmd+Enter`, `Esc`), filter chips (`All`, `Text`, `Links`, `Files`, `★`), and offline inline-SVG QR codes.
- Multi-file uploads (file picker, drag-and-drop, clipboard screenshot paste) with upload progress bar and safe inline previews for Markdown, CSV/TSV, JSON, code/diffs, PDF, audio, video, and raster images.
- Star bookmarking, short permalinks (`/pastebin/id/<id>` or `?id=<id>`), `hosts.txt` IP label mapping, and Tailscale header support.
- `bloop` POSIX shell CLI helper for posting, listing, searching, fetching, starring, and deleting entries.
- Built-in `/help` page (`?help=1` or `PATH_INFO=/help`) with Web UI usage, keyboard shortcuts, `bloop` CLI examples, HTTP/CGI API reference, and `curl` examples; linked via `?` in the header.
- Nix flake (`flake.nix` / `flake.lock`) targeting `x86_64-linux` with `pincast`, `bloop`, and `ftlc` packages, checks, and devShell.
- GitHub Actions release workflow (`.github/workflows/release.yml`) to build, test, package, and publish GitHub Releases on `v*` tags.
- Screenshot of the web UI in `README.md`.
- Unit and SQLite FTS5 integration tests in `tests/pastebin_tests.cpp` (8 tests).

### Fixed
- Fixed Python f-string `SyntaxError` in `bloop` `list` and `search` subcommands caused by escaped quotes inside f-string expressions (`{e[\"id\"]:<4}`), extracting `eid`, `created`, and `kind` into local variables before formatting.
