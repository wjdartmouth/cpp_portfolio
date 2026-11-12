# spend

`spend` is a local expense ledger. Amounts are integer minor units in SQLite, so `4.75` is stored as `475` and never as a binary float. The CLI prints decimal major units.

## Build and run

```bash
cmake --preset debug && cmake --build --preset debug
./build/debug/apps/spend/spend --help
```

The database is chosen in this order: `--db`, then `SPEND_DB`, then `$XDG_DATA_HOME/spend/spend.db`, then `$HOME/.local/share/spend/spend.db`, then `./spend.db`. Parent directories are created when needed.

```bash
spend --db ./spend.db add 4.75 "bus" --category transit
spend --db ./spend.db add 12 "lunch" --category food --currency eur --date 2026-11-13
spend --db ./spend.db list --month 2026-11
spend --db ./spend.db summary
spend --db ./spend.db export --category transit > transit.csv
```

## Commands

Global option: `--db PATH`. Put it before the subcommand (`spend --db file add ...`).

| Command | What it does |
| --- | --- |
| `add AMOUNT NOTE` | Record an expense. `--category` (default `general`), `--date` (default today, local), `--currency` (default `USD`). |
| `list` | Newest first. `--month YYYY-MM`, or `--from` / `--to` as inclusive dates. `--category`. `--limit` (default 50, max 1000). |
| `summary` | Totals by currency, then category. Currencies are not added together. |
| `categories` | Distinct categories and how many expenses use them. |
| `edit ID` | Change `--amount`, `--note`, `--category`, `--date`, or `--currency`. At least one is required. |
| `remove ID` | Delete one row. Exit 1 if the id does not exist. |
| `export` | CSV on stdout, same filters as `list`, capped at 10,000 rows. |

`--month` and `--from` / `--to` cannot be combined. Dates must be real calendar days (`2024-02-29` is accepted, `2023-02-29` is not).

## Amounts, categories, CSV

- `12`, `12.50`, `0.5`, `.50`, and `$4` are accepted. `0`, negatives, thousands separators, and a third decimal place are not.
- Currency is three letters and stored uppercase.
- Categories are lowercase. Spaces become `-`, so `Bus Fare` is `bus-fare`. Anything outside letters, digits, `-`, and `_` is rejected.
- Notes are required on `add`, trimmed, and limited to 500 characters.
- CSV quotes fields that contain commas or quotes. A note that starts with `=`, `+`, `-`, or `@` is prefixed with a single quote so a spreadsheet does not treat it as a formula.

```text
id,spent_on,category,amount,currency,note,created_at
1,2026-11-12,transit,4.75,USD,bus,2026-11-12T15:04:01.123456Z
```

`amount` in the CSV is the decimal form. The database column is `amount_cents`.

## Tests

```bash
ctest --preset debug -R 'ParseAmount|ParseDate|ParseMonth|Store|Format.Csv|Commands'
```

Parser tests cover leap years and month bounds, including December rolling into the next year. Store tests use an in-memory database. Command tests pass `--db` pointing at a temporary file, or set the path through the `Environment` argument, so they do not write into your home directory.
