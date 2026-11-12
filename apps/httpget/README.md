# httpget

`httpget` fetches one or more HTTP(S) URLs. A single URL prints the body, like curl. Several URLs run together, up to `--jobs` at a time, and print a table. `--json` prints one object per URL for scripts.

Transfers run on the calling thread through libcurl's multi interface. That is concurrent I/O without a thread per request. The client is not safe for overlapping `execute()` calls on the same instance.

## Build and test

From the repository root:

```bash
cmake --preset debug && cmake --build --preset debug
ctest --preset debug -R 'httpget|Retry|ParseArgs|Format|Client|Run'
./build/debug/apps/httpget/httpget --help
```

## Examples

```bash
httpget https://example.com
httpget --json --retry 2 --jobs 8 https://example.com https://example.org
httpget --output-dir ./pages --url-file urls.txt
httpget --fail --header 'Accept: application/json' https://example.com
printf '%s\n' https://example.com https://example.org | httpget --json --jobs 4 -
```

`--url-file` ignores blank lines and lines whose first non-space character is `#`. A positional `-` reads the same format from stdin, and refuses a terminal so it does not sit there waiting.

## Behavior worth knowing

- Only `http` and `https` are allowed, including on redirects. `file://` is rejected before curl runs.
- By default each URL is attempted once. `--retry N` adds N extra attempts. The delay starts at `--backoff-ms` (default 200), doubles, and is capped by `--max-backoff-ms`. A random value between half and the full delay is used. A `Retry-After` delta in seconds replaces that delay and is capped at 60 seconds. An HTTP-date `Retry-After` is ignored.
- Retries apply to transport failures and to statuses 408, 425, 429, 500, 502, 503, and 504. GET and HEAD retry with `--retry`. Other methods also retry when you pass `--retry-all`.
- Bodies are kept when they will be printed or saved. A multi-URL summary only counts bytes, up to `--max-size` (default 32 MiB). Over the limit, the transfer stops and the result is an error, not a truncated body.
- libcurl's proxy environment variables (`http_proxy`, `https_proxy`, `no_proxy`) are left enabled. Certificate verification is left on.
- Exit status is 0 when every transfer produced an HTTP status below 400, 1 when a transfer failed or `--fail` saw a status of 400 or higher, and 2 for a bad command line.

## JSON

`--json` writes an array. `--include-body` adds `body` when the payload is valid UTF-8, otherwise `body: null` and `body_base64` (base64url, no padding).

```json
{
  "url": "https://example.com",
  "final_url": "https://example.com/",
  "method": "GET",
  "status": 200,
  "bytes": 1256,
  "elapsed_ms": 83,
  "attempts": 1,
  "error": null,
  "saved_to": null
}
```

## Layout

The library behind the binary is what the tests call. `main` only forwards `argv` to `httpget::run`.

| Piece | Role |
| --- | --- |
| `src/client.cpp` | curl multi loop, timeouts, retries |
| `src/retry.cpp` | which failures are worth another attempt, and the backoff |
| `src/options.cpp` | CLI11 parsing |
| `src/format.cpp` | table and JSON |
| `src/run.cpp` | saving bodies and choosing the exit status |
