**English** | [Svenska](README.sv.md)

# Klotter

Draw on top of anything on your screen in Windows. Small, free and no account. Plain C++/Win32 that sleeps completely when nothing happens.

![Strokes, shapes, highlighter and text](skarmbild.png)

## The toolbar and its menu

![The Klotter toolbar with the pen selected, and the menu under the three dots](toolbar.png)

## Install

Download `Klotter-Setup.exe` from the [latest release](../../releases/latest) and run it. No administrator rights needed.
Klotter shows up in the Start menu and is uninstalled as usual under Settings → Apps.

The app is in English. Choose Swedish in the installer, or later under **…** → *Language (språk)*.

The file is not signed, so Windows SmartScreen may warn. Choose *More info* → *Run anyway* if you trust it.

## Hotkeys

All of them can be changed under **…** at the bottom of the toolbar.

| Keys | Action |
|---|---|
| Ctrl+Shift+1 | Show/hide ink |
| Ctrl+Shift+2 | Mouse pointer (clicks go through the ink) |
| Ctrl+Shift+3 / 4 / 5 | Pen / highlighter / eraser |
| Ctrl+Shift+6 / 8 / 7 | Undo / redo / clear all |
| Ctrl+Shift+L / A / R / E / T | Line / arrow / rectangle / ellipse / text |
| Ctrl+Shift+W / B | Whiteboard / blackboard |
| Ctrl+Shift+F | Fading ink |
| Ctrl+Shift+PrtSc | Screenshot (drag an area, click for the full screen) |
| Ctrl+Shift+0 | Show/hide toolbar |
| Ctrl+Shift+9 | Previous color |
| Alt+Shift+1–6 | Quick colors |

## Limitations

- Not visible over games in exclusive fullscreen. Use borderless windowed mode.
- One pen or finger at a time. Pen pressure and touch have not been tested on real hardware.

## Build it yourself

```powershell
winget install MartinStorsjo.LLVM-MinGW.UCRT
winget install JRSoftware.InnoSetup
powershell -ExecutionPolicy Bypass -File build.ps1
```

This compiles, runs the self-test and puts the installer in `dist`.

## License

[MIT](LICENSE)
