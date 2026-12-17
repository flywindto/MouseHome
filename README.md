# MouseHome

**A tiny, native Windows utility that brings your mouse cursor home.**

Wiggle the mouse rapidly. MouseHome recognizes the gesture, moves the cursor to the center of the current monitor, briefly holds it there, then gives movement control back.

No window. No tray icon. No keyboard shortcut needed to trigger it.

## Download

**Latest build: MouseHome v0.4 — Windows x64**

[Download the latest Windows build from GitHub Actions](https://github.com/flywindto/MouseHome/actions/workflows/build.yml)

On the run page, find **Artifacts** and download **MouseHome-Windows-x64**. Extract the ZIP and keep \`MouseHome.exe\` and \`MouseHome.ini\` together.

> Actions artifacts are temporary build downloads and may expire. A permanent versioned Release will be added when one is published.

## How it works

1. Rapidly move the mouse back and forth.
2. MouseHome detects the configured gesture.
3. It takes control of pointer movement and centers the cursor on the monitor you're using.
4. It holds the pointer briefly, then restores normal movement.

Mouse clicks and the scroll wheel remain usable during the brief movement lock.

**Emergency exit:** \`Ctrl + Alt + F12\`

## Configure it

MouseHome reads \`MouseHome.ini\` from the same folder as \`MouseHome.exe\`.

- The default INI file is included in the download. If it is missing, MouseHome creates one on startup.
- Open it with Notepad, edit the values, save, and restart MouseHome.
- Changing settings does **not** require recompiling the program.
- Missing, invalid, or out-of-range values fall back to their built-in defaults.

| Setting | Default | Allowed range | Meaning |
| --- | ---: | ---: | --- |
| \`GestureWindowMs\` | 1000 | 100–10000 | Gesture recognition window (ms) |
| \`MinReversals\` | 4 | 1–20 | Required direction reversals |
| \`MinPathPixels\` | 120 | 20–5000 | Minimum accumulated movement (px) |
| \`MinVectorPixels\` | 5 | 1–100 | Minimum individual movement segment (px) |
| \`ReversalThreshold\` | -0.5 | -1.0–0.0 | How sharply movement must reverse |
| \`LockDurationMs\` | 1000 | 100–10000 | Movement lock after centering (ms) |

The distributed defaults preserve the behavior tested in v0.3.

## Build from source

MouseHome is written in C and uses the Windows API. It has no third-party runtime dependencies.

The GitHub Actions workflow builds the Windows x64 executable automatically when changes are pushed to \`main\`. You do not need Visual Studio to use the prebuilt download.

## Safety and compatibility notes

- The executable is not code-signed. Windows SmartScreen may show a warning.
- MouseHome installs a low-level mouse hook and intercepts pointer movement only during takeover and the short lock period.
- The emergency exit hotkey is available while the program is running.

## Project status

MouseHome is a small personal utility shared publicly. The current development version is **v0.4**.

## License

No license has been applied yet. The repository is publicly viewable, but that alone does not grant permission to redistribute or publish modified copies. A license can be added if the author chooses one.
