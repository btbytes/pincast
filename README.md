# pincast (`pb` — C++ / FTLC)

A fast, compact, mobile-friendly CGI pastebin written in **C++23** and compiled with [**FTLC**](https://rysana.com/ftlc) (*Faster Than Light Compiler*) with statically linked **SQLite 3 FTS5** storage.

It is an exact C++ port of `../pastebin`, designed for sharing quick messages, links, screenshots, and files across devices on a **Tailscale** tailnet. No authentication is required because access is restricted to the tailnet.

## Screenshot

![pincast web UI](docs/screenshot.png)

## Features

- **Ultra-compact, mobile-first UI** with manual dark/light mode toggle (`prefers-color-scheme` default), adjustable font size (`A-`/`A+`, `12px–24px`, persisted in `localStorage`), and zero external CDN/font dependencies.
- **Keyboard shortcuts:** `/` focuses search, `n` focuses the compose textarea, `Ctrl/Cmd+Enter` posts, `Esc` blurs inputs or closes the QR modal.
- **Sticky search & filter chips** (`All`, `Text`, `Links`, `Files`, `★`) with live counts, backed by SQLite FTS5 prefix search + instant client-side filtering.
- **Quick compose at the top** with entries listed strictly in **descending order** (newest first).
- **Multiple files & screenshots:** `<input multiple>`, drag-and-drop onto the compose box, clipboard screenshot paste (`Ctrl+V` / `Cmd+V`), and an `XMLHttpRequest` upload progress bar.
- **Rich format previews (XSS-safe):**
  - **Markdown** (`.md`, `.markdown`, `.mdx`, and auto-detected pasted Markdown) with `MD`/`Src` toggle.
  - **CSV / TSV** scrollable HTML tables with sticky headers.
  - **JSON** pretty-printed and syntax-highlighted.
  - **Code / config / logs / markup** (`.txt`, `.log`, `.sh`, `.py`, `.js`, `.ts`, `.rs`, `.blood`, `.go`, `.c`, `.cpp`, `.sql`, `.yaml`, `.toml`, `.diff`, `.html`, `.xml`, `.svg`, etc.) with syntax highlighting (`.html`/`.svg`/`.xml` always stay escaped).
  - **PDF**, **audio** (`mp3`, `wav`, `ogg`, `m4a`, `flac`), **video** (`mp4`, `webm`, `ogv`, `mov`), and **raster images** (`png`, `jpg`, `gif`, `webp`) preview inline.
- **Collapsible long pastes** (>15 lines or >1200 chars), automatically expanded on permalink view.
- **Short permalinks & offline QR codes:** `/pastebin/id/<id>` behind Caddy (or `?id=<id>` directly on CGI), plus a small offline inline-SVG QR button on every entry (switches between permalink and target URL for links).
- **Hostname labels:** persisted optional `host` input (`localStorage`), falling back to Tailscale headers (`Tailscale-Node`, `Tailscale-User-Login`, `Tailscale-User-Name`), optional `hosts.txt` mapping (`<ip> <label>`), and `REMOTE_ADDR` / `X-Forwarded-For`.
- **Star (`★`):** Bookmark entries for quick filtering (no pinning — order stays strictly descending). Entries are kept forever unless explicitly deleted.
- **`bloop` CLI helper** installed to `~/.local/bin/bloop`.

## Design Choices

| Area | Choice | Why |
|---|---|---|
| **Compiler / Runtime** | Single **static** C++23 CGI binary built with **FTLC** | Zero shared-library dependencies, zero daemon memory, instant startup, ~0.1s SQLite amalgamation compilation with `ftlc`. |
| **Database** | **SQLite 3.55.0** amalgamation compiled directly by `ftlc` with FTS5 | FTLC links only object files it compiles itself. Compiling `sqlite3.c` with `ftlc` yields a fully static binary with real **FTS5** (`unicode61 remove_diacritics 2`, `prefix='2 3 4'`), triggers, `ON DELETE CASCADE`, `WAL` mode, `synchronous=NORMAL`, `busy_timeout=5000`, `mmap_size=64 MiB`, `cache_size=8 MiB`, `temp_store=MEMORY`, `auto_vacuum=INCREMENTAL`, and `PRAGMA optimize`. |
| **File storage** | Raw files in `~/appdata/pastebin/files/` (`0700`) | Keeps binary uploads out of SQLite so metadata queries and FTS5 stay tiny and fast. Stored outside `public_html`. Atomic write-then-rename. |
| **Multi-file model** | `entries` + `entry_files` (foreign key cascade) | One post can carry 0, 1, or N files; deleting an entry removes metadata and unlinks every attached file. |
| **Routing** | Query-string routes + optional Caddy `/id/<id>` rewrite | Works under any CGI server out of the box; pretty `/pastebin/id/1` permalinks when `SCRIPT_NAME` ends with `/`. |
| **Frontend** | Zero external deps (inline CSS + compact vanilla JS) | Works completely offline on an isolated tailnet; includes plain-HTTP clipboard fallback (no HTTPS requirement for `Copy`). |
| **Security hygiene** | Escaped HTML, strict URL scheme check, filename sanitization, MIME allowlist, `nosniff` | Even on a trusted tailnet, prevents XSS from pasted HTML/Markdown/SVG, path traversal, and non-raster inline execution. |
| **Retention** | Keep forever until deleted | Simple and predictable for a personal tailnet store; `★` bookmarks entries for quick filtering. |

## Project Layout

```text
src/
  http_parse.hpp/.cpp       # URL-encoded & binary-safe multipart/form-data parser
  store.hpp/.cpp            # SQLite3 + FTS5 schema, CRUD, format classifiers, JSON encoder
  render.hpp/.cpp           # Compact HTML/CSS/JS UI, Markdown/CSV/JSON/code preview, offline QR
  main.cpp                  # CGI entrypoint, env config, routing, HTTP responses
tests/
  pastebin_tests.cpp        # Unit + SQLite FTS5 integration tests
third_party/sqlite/
  sqlite3.c, sqlite3.h, ... # Official SQLite amalgamation compiled by ftlc (static, FTS5 enabled)
bloop                       # POSIX shell CLI helper
Makefile                    # build, test, check, fetch-sqlite, install, install-cli, dev, clean
```

## Build, Test & Install

Requires `ftlc` (tested with `ftlc 0.4.22 (x64-linux)`).

### `ftlc` Notes

- `ftlc` produces **fully static** executables and only links object files compiled by `ftlc` itself (prebuilt GCC/Clang `.o`/`.a` archives such as system `libsqlite3.a` are rejected).
- This project fetches the official **SQLite 3.55.0** amalgamation into `third_party/sqlite/` and compiles `sqlite3.c` directly with `ftlc` using `-DSQLITE_ENABLE_FTS5 -DSQLITE_OMIT_LOAD_EXTENSION -DSQLITE_THREADSAFE=1` (~0.13s at `-O3`).
- The resulting CGI binary (`build/pastebin.cgi`) is **1.9 MB**, statically linked, and has zero runtime dependency on `libsqlite3.so` — ideal for dropping straight into a `cgi-bin/` directory for Caddy.
- Application code (`src/*.cpp`) compiles cleanly with `-std=gnu++23 -O3 -Wall` and zero warnings (warnings shown during builds come from `third_party/sqlite/sqlite3.c`).

```sh
make build         # builds static build/pastebin.cgi (compiles sqlite3.c with FTS5 on first build)
make test          # builds and runs tests/pastebin_tests.cpp (7 unit + SQLite FTS5 tests)
make check         # syntax-checks all C++ sources with ftlc -fsyntax-only
make fetch-sqlite  # (re-)downloads the official SQLite amalgamation into third_party/sqlite/
make install       # installs CGI to ~/public_html/cgi-bin/pastebin.cgi,
                   # creates ~/appdata/pastebin/ (0700), installs ~/.local/bin/bloop
make dev PORT=8080 # local smoke test via Python's built-in CGI server
```

To build without optimizations for fastest iteration:

```sh
make OPT=-O0 build
```

### Nix

This repo includes a `flake.nix` (and `flake.lock`) targeting `x86_64-linux`. It fetches `ftlc` 0.4.22, builds `pastebin.cgi`, runs `make test` in `checkPhase`, and wraps `bloop` with its runtime tools (`coreutils`, `curl`, `hostname`, `python3`).

```sh
nix build              # builds result/bin/pastebin.cgi and result/bin/bloop
nix build .#bloop      # builds only the wrapped bloop CLI
nix build .#ftlc       # builds only the ftlc compiler
nix flake check        # builds pincast and runs all tests
nix develop            # shell with ftlc, make, python3, curl, and unzip
```

### Verification

- `make build`: produces executable `build/pastebin.cgi` (`1.9 MB`, static, FTS5 enabled).
- `make test`: passes all 7 unit and SQLite FTS5 integration tests (`percent_decode`/urlencoded, multipart multi-file upload, filename sanitization & MIME/preview classification, HTML escaping/linkify/line count, byte formatting, SQLite FTS5 CRUD/star/delete cleanup, `hosts.txt` lookup).
- CGI smoke tests verified `GET /pastebin/` (`200 OK`), `POST ?format=text` (`201 Created`), `GET ?format=json`, `POST ?action=star&format=json` (`{"starred":true}`), `GET ?raw=1`, and `POST ?action=delete&format=json` (`{"ok":true}`).

### Environment Variables

| Variable | Default | Description |
|---|---|---|
| `PASTEBIN_DATA_DIR` | `$HOME/appdata/pastebin` | Directory holding `pastebin.db`, `files/`, and optional `hosts.txt` |
| `PASTEBIN_MAX_BYTES` | `52428800` (50 MiB) | Maximum POST body size accepted by the CGI binary |

### Optional `hosts.txt`

Place `~/appdata/pastebin/hosts.txt` to map tailnet IPs to friendly labels when no explicit host label or Tailscale header is present:

```text
# ip          label
100.64.0.10   macbook
100.64.0.20   iphone
```

## Deploying with Caddy (`cgi-bin`)

Requires Caddy built with the [`caddy-cgi`](https://github.com/aksdb/caddy-cgi) plugin (`order cgi before file_server` in the global options block). If your Caddy binary does not include it yet, build one with `xcaddy`:

```sh
xcaddy build --with github.com/aksdb/caddy-cgi/v2
```

### 1. Build and install the CGI binary

```sh
make install
```

This builds the static `build/pastebin.cgi`, copies it to `~/public_html/cgi-bin/pastebin.cgi` (`0755`), creates `~/appdata/pastebin/` and `~/appdata/pastebin/files/` (`0700`), and installs the `bloop` CLI helper to `~/.local/bin/bloop`.

> Make sure the user running Caddy has read/execute permission on `~/public_html/cgi-bin/pastebin.cgi` (and traverse `+x` on parent directories) and read/write access to `~/appdata/pastebin/`.

### 2. Caddyfile configuration

```caddyfile
{
	order cgi before file_server
}

:8080 {
	# Redirect /pastebin -> /pastebin/
	handle /pastebin {
		redir * /pastebin/ 308
	}

	# Help page rewrite: /pastebin/help -> /pastebin/?help=1
	@pastebin_help path_regexp pb_help ^/pastebin/help/?$
	handle @pastebin_help {
		rewrite * /pastebin/?help=1
		cgi * /home/pradeep/public_html/cgi-bin/pastebin.cgi {
			script_name /pastebin/
			dir /home/pradeep/public_html/cgi-bin
			env PASTEBIN_DATA_DIR=/home/pradeep/appdata/pastebin
			env PASTEBIN_MAX_BYTES=52428800
			pass_env HOME PATH LANG
		}
	}

	# Short permalink rewrite: /pastebin/id/1 -> /pastebin/?id=1
	@pastebin_id path_regexp pb_id ^/pastebin/id/([0-9]+)/?$
	handle @pastebin_id {
		rewrite * /pastebin/?id={re.pb_id.1}
		cgi * /home/pradeep/public_html/cgi-bin/pastebin.cgi {
			script_name /pastebin/
			dir /home/pradeep/public_html/cgi-bin
			env PASTEBIN_DATA_DIR=/home/pradeep/appdata/pastebin
			env PASTEBIN_MAX_BYTES=52428800
			pass_env HOME PATH LANG
		}
	}

	# Main app at /pastebin/ (raises body limit for 50 MiB uploads + multipart framing)
	handle /pastebin/ {
		request_body {
			max_size 52MB
		}
		cgi * /home/pradeep/public_html/cgi-bin/pastebin.cgi {
			script_name /pastebin/
			dir /home/pradeep/public_html/cgi-bin
			env PASTEBIN_DATA_DIR=/home/pradeep/appdata/pastebin
			env PASTEBIN_MAX_BYTES=52428800
			pass_env HOME PATH LANG
		}
	}

	# Optional direct CGI path (uses ?id=1 permalinks)
	handle /cgi-bin/pastebin.cgi {
		request_body {
			max_size 52MB
		}
		cgi * /home/pradeep/public_html/cgi-bin/pastebin.cgi {
			script_name /cgi-bin/pastebin.cgi
			dir /home/pradeep/public_html/cgi-bin
			env PASTEBIN_DATA_DIR=/home/pradeep/appdata/pastebin
			env PASTEBIN_MAX_BYTES=52428800
			pass_env HOME PATH LANG
		}
	}
}
```

> When `script_name` ends with `/`, the app automatically emits `/pastebin/id/<id>` for entry permalinks and QR codes.

### 3. Validate, reload, and verify

```sh
caddy validate --config /path/to/Caddyfile
caddy reload --config /path/to/Caddyfile

# Smoke test against Caddy
curl -i http://127.0.0.1:8080/pastebin/
curl -fsS -X POST -d "text=hello+caddy&host=devbox" "http://127.0.0.1:8080/pastebin/?format=text"
curl -fsS "http://127.0.0.1:8080/pastebin/?format=json&limit=5"
```

### Direct CGI smoke test (without Caddy)

You can also run the compiled binary directly with CGI env vars:

```sh
TMPD=$(mktemp -d)
PASTEBIN_DATA_DIR="$TMPD" REQUEST_METHOD=GET SCRIPT_NAME=/pastebin/ ./build/pastebin.cgi | head -n 5
rm -rf "$TMPD"
```

## `bloop` CLI Usage

Configure once:

```sh
mkdir -p ~/.config/bloop
echo "https://<tailnet-host>/pastebin/" > ~/.config/bloop/url
```

Examples:

```sh
cmd | bloop                     # pipe stdin
bloop "quick message"           # post text
bloop https://example.com       # post link (auto-classified as link)
bloop shot.png spec.md          # upload multiple files
bloop -m "logs" a.log b.log     # upload files with a note
bloop -l 10                     # list latest 10 entries
bloop -s "caddy deploy"         # FTS5 prefix search
bloop -g 42                     # fetch raw entry / first file
bloop -S 42                     # toggle star on entry #42
bloop -d 42                     # delete entry #42
```

## HTTP / CGI Endpoints

| Request | Description |
|---|---|
| `GET /pastebin/` | Front page (`?q=` search, `?f=all\|text\|link\|file\|starred`, `?limit=`) |
| `GET /pastebin/help` | Built-in usage & examples page (also `?help=1` or `PATH_INFO=/help`) |
| `GET /pastebin/id/<id>` | Permalink view (also `?id=<id>`) |
| `GET /pastebin/?raw=<id>` | Raw text or first uploaded file |
| `GET /pastebin/?view=<id>` | Raw text or first uploaded file inline (if MIME allowlisted) |
| `GET /pastebin/?file=<fid>` | Download file (`&inline=1` for safe media/PDF, `&preview=1` for Markdown/CSV/JSON/code) |
| `GET /pastebin/?format=json` | JSON API for scripting |
| `POST /pastebin/` | Create entry (urlencoded or multipart; add `?format=text` or `?format=json` for CLI) |
| `POST /pastebin/?action=star` | Toggle star (`id=<id>`) |
| `POST /pastebin/?action=delete` | Delete entry and its stored files (`id=<id>`) |
