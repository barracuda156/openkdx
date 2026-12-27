# Configuration file

`loadConfig()` (`core/src/server/config.cpp`) reads a file into a `ServerConfig`. Keys the
file does not name keep the value the struct had. On an error the struct is left untouched
and the message reads `file:line: sentence`. A sample is in `core/data/openkdxd.conf.sample`.

## Format

One `key = value` per line; blanks around key and value are dropped; empty lines and lines
starting with `#` are skipped; `\r` before the line end is dropped. A line without `=`, an
unknown key and a key given twice are errors. A value in double quotes loses the quotes;
inside them `\n`, `\"` and `\\` are understood and any other backslash is an error. Nothing
may follow the closing quote. An unquoted value is taken as it is. The file may be 1 MB.

A path not starting with `/` is relative to the folder of the configuration file.

## Keys

| key | field | value |
|---|---|---|
| `name` | `name` | text, at most 255 bytes |
| `description` | `description` | text, at most 255 bytes |
| `hostname` | `hostname` | text, at most 255 bytes |
| `greeting` | `greeting` | text |
| `greeting_file` | `greeting` | path; whole contents, at most 65536 bytes, line ends made `\n` |
| `bind` | `bindAddress` | text |
| `port` | `port` | 1 to 65535 |
| `share` | `shareRoot` | path |
| `data` | `dataDir` | path |
| `follow_outside_links` | `followOutsideLinks` | `yes` or `no` |
| `max_connections` | `maxConnections` | 1 to 100000 |
| `max_per_address` | `maxPerAddress` | 1 to 100000 |
| `max_transfers_per_user` | `maxTransfersPerUser` | 1 to 1000 |
| `idle_timeout` | `idleTimeout` | 0 to 86400000 |

## Decisions

- `greeting` with `greeting_file` is an error named at the line of the second of the two.
  A greeting file that cannot be read or is too large is named at the `greeting_file` line.
- `port = 0` is refused, though the struct allows it (tests use it directly).
- An empty `share` or `data` stays empty and is not made relative.
- `ServerConfig::idleTimeout` is commented as seconds; the range 0 to 86400000 suggests
  milliseconds. The value is stored as given; the engine must decide which it is.
- Numbers are plain decimal digits, up to nine of them; no sign, no spaces inside.
- Not verified: text with bytes that are not UTF-8 is stored as it is.
