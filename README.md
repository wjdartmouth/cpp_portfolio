# cpp_portfolio

[![CI](https://github.com/wjdartmouth/cpp_portfolio/actions/workflows/ci.yml/badge.svg?branch=main)](https://github.com/wjdartmouth/cpp_portfolio/actions/workflows/ci.yml)

Jian Wang

Three C++23 programs and one shared library. `httpget` fetches URLs concurrently, `markd` serves a local bookmark API, and `spend` records expenses as integer cents. `sqlitepp` is the only shared code: both tools that store data need the same RAII around SQLite.

| Program | Binary | What it is for |
| --- | --- | --- |
| [httpget](apps/httpget/README.md) | `httpget` | Fetch one URL or many, with bounded concurrency, retries, and JSON output |
| [markd](apps/markd/README.md) | `markd` | Local REST service for bookmarks |
| [spend](apps/spend/README.md) | `spend` | Expense ledger stored as integer cents in SQLite |

## Layout

```text
apps/httpget     concurrent HTTP client
apps/markd       bookmark HTTP service
apps/spend       expense CLI
libs/sqlitepp    connection, statement, and transaction wrappers
cmake            warnings, sanitizers, fetched dependencies
```

`httpget` talks to the network through libcurl's multi interface: one thread, many transfers in flight, a cap set by `--jobs`. `markd` is an HTTP service on loopback with versioned routes, migrations, request ids, and a clean shutdown on SIGINT or SIGTERM. `spend` never puts money in a `double`.

## Build

Linux, CMake 3.24 or newer, Ninja, and a C++23 compiler. GCC 13 and Clang 18 are what CI runs. You also need the libcurl and SQLite development packages.

```bash
sudo apt-get install cmake ninja-build pkg-config g++ libcurl4-openssl-dev libsqlite3-dev
cmake --preset debug
cmake --build --preset debug
ctest --preset debug
```

The `debug` preset turns on AddressSanitizer and UndefinedBehaviorSanitizer. `cmake --preset release` is the unsanitized build. The first configure clones pinned dependencies (nlohmann/json, CLI11, cpp-httplib, spdlog, GoogleTest), so it needs network access once.

Without the presets:

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug -DPORTFOLIO_ENABLE_SANITIZERS=ON
cmake --build build
ctest --test-dir build --output-on-failure
```

Install the three binaries with `cmake --install build --prefix /usr/local`.

## Dependencies

Fetched with CMake `FetchContent` at a release tag. The commit for each tag is recorded in [`cmake/Dependencies.cmake`](cmake/Dependencies.cmake).

| Library | Used by | Why it is here |
| --- | --- | --- |
| libcurl | httpget | Redirects, TLS, and the multi interface. Installed from the system so TLS trust stays with the distro. |
| SQLite | markd, spend | Local storage. Also from the system package. |
| [cpp-httplib](https://github.com/yhirose/cpp-httplib) v0.66.0 | markd, httpget tests | Small embedded HTTP server. TLS and compression are compiled out; markd is a loopback service. |
| [nlohmann/json](https://github.com/nlohmann/json) v3.12.0 | httpget, markd | JSON for the CLI and the API. |
| [CLI11](https://github.com/CLIUtils/CLI11) v2.7.2 | all three CLIs | Subcommands, help, and validation. |
| [spdlog](https://github.com/gabime/spdlog) v1.15.3 | markd | Request logs with a level and a timestamp. |
| [GoogleTest](https://github.com/google/googletest) v1.16.0 | tests | Unit and in-process HTTP tests. |

Nothing in the default path needs an API key. `httpget` can fetch public URLs or a server you start yourself. `markd` and `spend` only touch a database file you name.

## Design notes

- C++23: `std::format`, `std::optional`, and the chrono calendar for real dates. Domain errors in `markd` use a small `Result` type with the same shape as `std::expected`. libstdc++ hides `std::expected` from Clang 18 because that compiler still reports `__cpp_concepts` as 201907, so the code carries its own.
- SQLite failures throw `sqlitepp::Error`. Invalid user input does not. Callers translate database errors at the edge (`markd` returns a generic 500 and logs the detail; `spend` prints it).
- `Database` and `Statement` are move-only. A statement must not outlive its connection. The wrapper is not a thread-safe pool. `markd` holds one connection behind a mutex, which is the right size for a personal bookmark file.
- Money is an integer number of minor units. `12.50` becomes `1250`. More than two decimal places is rejected rather than rounded.
- Tests do not call the public internet. HTTP tests start cpp-httplib on `127.0.0.1` and an ephemeral port.

## CI

[`.github/workflows/ci.yml`](.github/workflows/ci.yml) builds and tests three ways on Ubuntu 24.04: GCC Debug with ASan and UBSan, GCC Release without sanitizers, and Clang Debug with the same sanitizers. UndefinedBehaviorSanitizer is configured to abort on error.

## Trying them together

```bash
cmake --build --preset debug
./build/debug/apps/markd/markd --db /tmp/bookmarks.db --port 8080
```

In another shell:

```bash
curl -s localhost:8080/health
curl -s -X POST localhost:8080/v1/bookmarks \
  -H 'content-type: application/json' \
  -d '{"url":"https://en.cppreference.com","title":"cppreference","tags":["cpp"]}'
./build/debug/apps/httpget/httpget --json --retry 2 http://127.0.0.1:8080/health
./build/debug/apps/spend/spend --db /tmp/spend.db add 4.75 "bus" --category transit
./build/debug/apps/spend/spend --db /tmp/spend.db summary
```

Each app's README has the full command and route reference.
