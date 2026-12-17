# MouseHome

A tiny native Windows utility. Rapidly wiggle the mouse to move the cursor to the center of the monitor currently containing it.

## Prototype behavior

- Detects at least 4 clear direction reversals within 1 second.
- Requires at least 120 pixels of accumulated pointer movement.
- Moves the pointer to the geometric center of the current monitor.
- Blocks pointer movement immediately when the gesture is recognized.
- Keeps physical mouse movement blocked for 1 second after the centering command succeeds.
- Mouse clicks and wheel input remain available during takeover and lock.
- Only MouseHome's own tagged SendInput centering event bypasses the hook.
- Emergency exit: **Ctrl + Alt + F12**.
- No window or tray icon.

## Build and download

GitHub Actions builds the Windows x64 executable automatically on pushes to the main branch.

1. Open the repository's Actions tab.
2. Open the latest Build MouseHome run.
3. Wait for the build job to finish successfully.
4. Download the MouseHome-Windows-x64 artifact.
5. Extract the ZIP and run MouseHome.exe.

You do not need Visual Studio or a local compiler.

## Notes

This is an early prototype and needs testing on real hardware, especially multi-monitor and mixed-DPI setups. The gesture thresholds may need tuning for different mouse sensitivities.

The executable is not code-signed, so Windows SmartScreen may display a warning. The source is available in this repository.
