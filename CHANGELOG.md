# Changelog

All notable changes to **OBS Multistream** are documented in this file.

## [1.0.3] — 2026-12-21

### Fixed
- **Custom encoder sharing key collision:** `VideoEncodingMode::CustomEncoder` now includes bitrate (`br`), service-override flag (`svc`), and canonically normalized JSON settings (`json`) in `canonical_share_key()`. Destinations with different custom bitrates no longer collide onto whichever encoder starts first, while equivalent JSON with different key ordering/whitespace cleanly shares an encoder.
- **Preflight summary API:** Added `PreflightSummary` and `summarize_preflight()` in `multistream-core` to report destination count, deduplicated dedicated video encoder count, borrowed destinations, and estimated total upload bitrate.
- Synced workspace version strings across `Cargo.toml`, `CMakeLists.txt`, UI, installer, and `README.md`.
- Added 3 regression unit tests covering bitrate key isolation, JSON normalization, and preflight encoder deduplication.

## [1.0.2] — 2026-12-21

### Fixed
- Previous maintenance release with 36-platform presets and Plexus Forge Qt6 UI.
