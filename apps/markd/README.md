# markd

`markd` is a small HTTP service for a personal bookmark file. It binds to `127.0.0.1` by default, stores rows in SQLite, and shuts down on SIGINT or SIGTERM after in-flight requests finish. TLS is intentionally not in the binary. If you expose it past the machine, put a proxy or an SSH tunnel in front.

## Build and run

```bash
cmake --preset debug && cmake --build --preset debug
./build/debug/apps/markd/markd --db ./bookmarks.db --port 8080
```

Flags override the environment. The environment overrides the defaults.

| Variable | Flag | Default |
| --- | --- | --- |
| `MARKD_HOST` | `--host` | `127.0.0.1` |
| `MARKD_PORT` | `--port` | `8080` |
| `MARKD_DB` | `--db` | `bookmarks.db` |

`--verbose` sets the log level to debug. Request lines are logged at info:

```text
[2026-11-12 15:04:01.221] [info] request_id=ab12 method=GET path=/health status=200 elapsed_ms=0
```

The request id comes from `X-Request-Id` when that header is 1–64 characters of letters, digits, `-`, or `_`. Otherwise the server generates one and returns it on the response.

## API

Errors are JSON:

```json
{"error": {"code": "invalid_argument", "message": "url must use http or https"}}
```

| Method | Path | Result |
| --- | --- | --- |
| GET | `/health` | `{"status":"ok"}` |
| GET | `/ready` | `{"status":"ready"}`, or 503 if SQLite does not answer |
| POST | `/v1/bookmarks` | 201, `Location`, and the bookmark |
| GET | `/v1/bookmarks` | a page of bookmarks |
| GET | `/v1/bookmarks/{id}` | one bookmark, or 404 |
| PATCH | `/v1/bookmarks/{id}` | replace the fields you send |
| DELETE | `/v1/bookmarks/{id}` | 204, or 404 |

Create body:

```json
{
  "url": "https://en.cppreference.com",
  "title": "cppreference",
  "notes": "optional",
  "tags": ["cpp", "docs"]
}
```

`url` and `title` are required. `notes` and `tags` default to empty. Tags are stored lowercase, deduplicated, and sorted. Letters, digits, `-`, and `_` only, at most 20 tags. URLs must be `http` or `https` and at most 2048 characters.

List query parameters:

| Param | Meaning |
| --- | --- |
| `q` | case-insensitive substring of url, title, or notes. `%` and `_` are literal. |
| `tag` | one tag, normalized the same way as on write |
| `limit` | 1–100, default 20 |
| `cursor` | opaque value from `next_cursor` |

Pages are ordered by `created_at` descending, then `id`. `next_cursor` is `null` on the last page. A bad cursor is 400, not an empty page.

PATCH sends only the fields to change. `"tags": []` clears tags. An empty object returns the bookmark unchanged.

```bash
curl -s -X POST localhost:8080/v1/bookmarks \
  -H 'content-type: application/json' \
  -d '{"url":"https://en.cppreference.com","title":"cppreference","tags":["cpp"]}'
curl -s 'localhost:8080/v1/bookmarks?tag=cpp&limit=20'
```

Request bodies are capped at 1 MiB.

## Storage

The schema is applied through `sqlitepp::Database::migrate`. Version 1 creates `bookmarks` and `bookmark_tags` with `ON DELETE CASCADE`. Foreign keys, a 5 second busy timeout, and WAL mode are turned on when the file is opened. The store keeps one connection and a mutex around every call. That is enough for a personal library; it is not a design for a large shared deployment.

## Tests

```bash
ctest --preset debug -R 'Bookmark|Server|ParseArgs.Flags'
```

Store tests use an in-memory database, including a concurrent create. HTTP tests bind an ephemeral port and talk to it with cpp-httplib's client. They do not need a free well-known port.
