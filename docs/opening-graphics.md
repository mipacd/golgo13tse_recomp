# Opening graphics and window title

The desktop window title is **Golgo 13: Top Secret Episode**.

## Original pause screen

The pause raster retains the heading bank through row 63, the portrait bank
through row 167, and the lower text bank from row 168. The previous boundaries
at 63/166 selected portrait tiles a row early and font tiles two rows early,
exposing stray pixels and a white line below the portrait. The corrected
`PauseDisplayLayout` includes the serial CHR-write settling rows at both splits.

The supplied Act 2 pause state was checked in FCEUX independently of the native
renderer. Connected death/retry/pause checks also cover native CPU pixels, GPU
tile commands, paused save/load, unchanged audio, and resuming gameplay.

## VSync and presentation timing

Display settings expose VSync separately from Match Refresh. VSync synchronizes
presentation to the monitor; Match Refresh controls higher-rate interpolated
presentation. All real-time modes use the same fixed game-update accumulator,
so monitor refresh cannot change game speed. With VSync off, software pacing
uses the selected presentation rate. Unsupported backends gray out VSync;
hidden/unpaced captures do not wait for the monitor.

Settings format V19 stores the VSync preference. Earlier profiles remain
readable, retaining the implicit VSync previously used by Match Refresh.

## Title portrait

The 8x16 sprite-zero marker begins at OAM Y `$8A`, but its first fourteen rows
are transparent. Its only opaque row is row 6 of lower tile `$F7` in CHR bank
`$0F`, so the hit occurs on row 153. The nine-row display delay keeps portrait
bank `$0E` through row 161, then selects font bank `$0D` on row 162. Starting
the delay at row 139 selected font tiles over the lower face/nose.

`SpriteRasterLayout` takes the marker's opaque-row offset separately from its
OAM Y. The existing pause layout keeps its own delay. Software pixels and GPU
tile commands consume the same corrected title bands.

## Intro helicopter colors

The ROM selects color `$0C` for the helicopter and `$10` for its gray detail.
Those indices remain unchanged. The generated RGB display table calibrates the
cyan family (`$0C/$1C/$2C/$3C`) to blue-teal through pale cyan. The previous RGB
profile made the dark shade green. The helicopter body now uses RGB `(24,60,94)`,
matching the dark body color observed in the supplied emulator image; brighter
cyan shades also correct the city colors. Existing sky and brick hues remain
unchanged. This changes displayed RGB values, not game state or saves.

The [NESdev NTSC video reference](https://www.nesdev.org/wiki/NTSC_video) describes
the analog signal model. The profile applies its emphasis delta to the calibrated
colors, retaining the game's tint/fade behavior. The runtime uses the generated
C++ lookup table; Python is only a development tool for regenerating it.

## Regression checks

`native_display_colors` checks blue-teal helicopter color, blue sky, red bricks,
neutral grays, black and all emphasis banks without requiring a ROM.
`native_opening_visuals` runs 6,000 power-on updates, checks that the original
helicopter color index is retained, compares the entire title to independent
portrait/font renderings and verifies GPU tile commands against software output.
`native_death_retry` checks the marker pattern and the title reached after death.
