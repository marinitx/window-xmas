# Contributing

Use the macOS Command Line Tools and run `make test` before submitting changes.
Keep changes focused and include reproduction steps and relevant validation.
Do not run live-window probes unattended: they create visible temporary windows.

## Compatibility contracts

- Keep `CFBundleIdentifier` as **`local.windowxmas.app`**: saved preferences
  live under it. Window Sweaters found that an identifier without the `.app`
  suffix failed menu-bar hosting on its development Mac.
- The default border width is 12 pt and the default outfit is the Santa hat.
  A default change must not overwrite a user's saved selection.
- AppKit UI, tracked-window state and geometry updates belong on the main thread.
  Keep slow window-list collection off it. Preserve resize suppression and
  window lifecycle safeguards when changing rendering.
- A visible status-item flag or successful WindowServer transaction does not
  prove that pixels are visible. Document the limits of automated checks.

## Visual changes

Run `make preview` and look at `outputs/xmas-preview.png`; it also prints how
long a full-screen redraw of each outfit takes at 2x. Outfits are redrawn on
resize and, for some, on every focus change, so keep those numbers low: draw
thousands of tiny shapes once into a cached stamp rather than per redraw.
Use original artwork.

## Manual checks

Test menu actions, dragging, resizing from every edge, close/minimize/restore,
overlapping apps, and a display transfer in each direction. Include the macOS
version and display arrangement when reporting a tracking problem. Avoid
including window titles, private content or personal configuration in reports.

Optional probes can be built with `make bin/live-display`, `make bin/live-resize`
and `make bin/live-order`. Read each probe's source for its scope before running.
