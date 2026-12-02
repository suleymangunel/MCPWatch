# Unused fonts

Not embedded in the firmware (moved out of `main/fonts/` before the public release, 2026-12-03); the watch uses one
font everywhere, TeX Gyre Adventor Bold (`main/fonts/`). Their licences stay with them:

- `Montserrat-Medium.ttf` — SIL Open Font License 1.1 (`OFL.txt`)
- `JetBrainsMono-Bold.ttf` — SIL Open Font License 1.1 (`JetBrainsMono-OFL.txt`)

LVGL's own built-in Montserrat bitmaps (the symbol fonts, `CONFIG_LV_FONT_MONTSERRAT_*`) are part of LVGL and are not
these files.
