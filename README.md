# arca-sqlite (`0.2026.12`)

Embedded SQLite library untuk Arca (`LumbungS3`, `TiraData`):
- Default production-ready: `PRAGMA journal_mode=WAL;`, `PRAGMA synchronous=NORMAL;`, `busy_timeout(5000)`
- Bundled lewat `[c_sources]` di `arca.toml`
- Prepared statements aman dari SQL Injection
