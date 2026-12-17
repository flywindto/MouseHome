# MouseHome

A tiny native Windows utility. Rapidly wiggle the mouse to move the cursor to the center of the monitor currently containing it.

## Behavior

- Detects a configurable number of clear direction reversals within a configurable time window.
- Requires a configurable minimum accumulated pointer path.
- Moves the pointer to the geometric center of the current monitor.
- Blocks pointer movement immediately when the gesture is recognized.
- Keeps physical mouse movement blocked for a configurable period after the centering command succeeds.
- Mouse clicks and wheel input remain available during takeover and lock.
- Only MouseHome's own tagged SendInput centering event bypasses the hook.
- Emergency exit: **Ctrl + Alt + F12**.
- No window or tray icon.

## Configuration

MouseHome reads \`MouseHome.ini\` from the same directory as \`MouseHome.exe\` when it starts.

- On the first launch, the program creates \`MouseHome.ini\` with the default settings.
- Edit the INI file with Notepad, save it, and restart MouseHome for changes to take effect.
- You do not need to rebuild or recompile the program when changing settings.
- If a value is missing, malformed, or outside its allowed range, MouseHome uses that setting's built-in default.
- Deleting the INI file is safe; the default file will be generated again on the next launch.

### Available settings

| Section / key | Default | Allowed range | Description |
| --- | ---: | ---: | --- |
| \`[Gesture] GestureWindowMs\` | 1000 | 100-10000 | Gesture recognition window, milliseconds |
| \`[Gesture] MinReversals\` | 4 | 1-20 | Required direction reversals |
| \`[Gesture] MinPathPixels\` | 120 | 20-5000 | Minimum accumulated pointer path, pixels |
| \`[Gesture] MinVectorPixels\` | 5 | 1-100 | Minimum individual movement vector, pixels |
| \`[Gesture] ReversalThreshold\` | -0.5 | -1.0-0.0 | Direction-change strictness; more negative means a sharper reversal is required |
| \`[Behavior] LockDurationMs\` | 1000 | 100-10000 | Movement lock after centering, milliseconds |

The defaults preserve the tested v0.3 behavior.

## Build and download

GitHub Actions builds the Windows x64 executable automatically on pushes to the main branch.

1. Open the repository's Actions tab.
2. Open the latest Build MouseHome run.
3. Wait for the build job to finish successfully.
4. Download the MouseHome-Windows-x64 artifact.
5. Extract the ZIP and run MouseHome.exe. The ZIP also contains the default MouseHome.ini file.

You do not need Visual Studio or a local compiler.

## Notes

MouseHome is written in native C with Win32 APIs and has no third-party runtime dependencies. The executable is not code-signed, so Windows SmartScreen may display a warning. The source is available in this repository.
