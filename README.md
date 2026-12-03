# 240 FPS Timing Assist (v2.0.0)

A [Geode](https://geode-sdk.org/) mod for Geometry Dash (`2.2091` / [Geode v6.0.0](https://github.com/geode-sdk/geode/releases)) that widens your timing window by an adjustable number of **240 FPS frames** with **zero input delay** and **no on-screen counter**.

## What It Does
1. **Early-Click & Orb Buffer:** Click and even let go early up to `N` frames before landing or touching an orb — it fires the jump on the exact frame you make contact (and fires instantly when you click on time).
2. **Ledge Grace (Coyote Time):** Clicking up to `N` frames late after leaving a platform still jumps.
3. **Spike & Hazard Timing Forgiveness:** Forgives near-miss edge grazes within `N` frames of 240 FPS travel, while direct hits still kill you normally.

## Controls (Customizable)
- **`F9`** — Open the **240 FPS Timing Assist** menu.
- **`F6`** — Turn the mod ON/OFF.
- **`F7` / `F8`** — Decrease / Increase forgiveness window by `1` frame (`4.17 ms` at 240 FPS).

## Important Before Installing
Remove the old `custom.input-delay-240.geode` from your `geode/mods/` folder so the old constant-delay mod doesn't run alongside this one.
