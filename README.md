# MouseHome

A tiny native Windows utility: rapidly wiggle the mouse to move the cursor to the center of the monitor currently containing it.

## Prototype behavior

- Detects repeated direction reversals in a short gesture (initial tuning: 650 ms).
- Requires at least 4 direction reversals and 240 pixels of accumulated movement.
- Moves the pointer to the geometric center of the current monitor.
- For 1 second after centering, physical mouse movement is suppressed so the pointer stays centered.
- Mouse clicks and wheel input remain enabled during that second; keyboard input is unaffected.
- Emergency exit: **Ctrl + Alt + F12**.
- No window or tray icon in this first prototype.

## Build and download

GitHub Actions builds the Windows x64 executable automatically on pushes to the main branch.

1. Open the repository's Actions tab.
2. Open the latest Build MouseHome run.
3. Wait for the build job to finish successfully.
4. Download the MouseHome-Windows-x64 artifact.
5. Extract the ZIP and run MouseHome.exe.

You do not need Visual Studio or a local compiler.

## Notes

This is an early prototype and needs real-world testing. The gesture thresholds may need adjustment for different mouse sensitivities and screen resolutions.

The executable is not code-signed, so Windows SmartScreen may display a warning. The source is available in this repository.
