# Changelog

All notable changes to `CameraViewCycle` are documented in this file.

## [1.0.0] - 2026-12-08

### Added
- Initial release for GTA VI Xbox Series build `1.0.2.1` (`0x6AF783D4`).
- `V` hotkey cycles `Close -> Medium -> Far -> First Person -> Close` on foot and in vehicles.
- Call-site hook at `RVA 0x042242BA` -> `0x020B9640` with safe First-Person restore on DLL unload.
