# Unused UI sources

Not built and not referenced by the firmware (moved out of `main/` before the public release, 2026-12-03):

- `radar_face.c` / `.h` — an earlier radar-style watch face (replaced by the STATION LOG face, `main/directives_face.c`)
- `glass_layers.c` — glass effect layers from an earlier theme
- `mcp_logo_big.c`, `mcp_logo_small.c` — logo sizes no longer used (`main/mcp_logo.c` is)
- `wifi_sign.c` — a Wi-Fi sign image no longer used

Kept for reference; to use one again, move it back to `main/` and add it to `SRCS` in `main/CMakeLists.txt`.
