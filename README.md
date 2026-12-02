# TILT

A puzzle-platformer where **you can't jump**. You turn gravity instead: walls become floors, ceilings become floors, and every shift sends you falling until something stops you.

Native C++17 with SDL3, which handles only the window, input and audio. Drawing runs on the GPU through **Metal on macOS**, **Direct3D 11/12 on Windows** and **Vulkan/OpenGL on Linux**. There is no game engine and no asset files: all graphics are vector-drawn and all music and sound effects are synthesized at runtime.

## Controls

| Key | Action |
| --- | --- |
| ← → / A D | Walk along the current floor (hold to keep walking) |
| Q | The wall on your **left** becomes the floor |
| E | The wall on your **right** becomes the floor |
| W / ↑ / Space | Flip: the ceiling becomes the floor |
| Z / Backspace | Undo |
| R | Restart level |
| H | Hint (shows the next optimal move) |
| Esc | Level select |
| M / F11 | Mute / fullscreen |

Gamepads work too: shoulders shift, A/Y flips, X undoes, B gives a hint, D-pad walks.

## Rules

- You fall until you hit something. You can't stop mid-fall.
- **Red spikes** kill you. Dying rewinds you one move.
- **Crystals** must all be collected before the **exit** opens.
- **Purple arrow pads** change gravity when you pass through them, even mid-fall.
- **Cracked blocks** hold you once and crumble when you leave them.
- Every level has a **par**: the minimum number of moves, computed by the built-in solver. Match it to earn a star.

## Build

Needs CMake 3.20+ and a C++17 compiler. SDL3 is downloaded automatically and linked statically, so the result is one self-contained app.

- **macOS:** `./build.sh`, then `open build/Tilt.app`. Needs the Xcode command-line tools (`xcode-select --install`).
- **Windows:** `build.bat`, then run `build\Release\Tilt.exe`. Needs Visual Studio 2022 with "Desktop development with C++".
- **Linux:** install the X11/Wayland/ALSA dev packages listed in `.github/workflows/build.yml`, then run `./build.sh`.

The GitHub Actions workflow builds all three platforms on every push.

## Tests

`tilt_solve` (run by `ctest` and by the build scripts) solves every level by breadth-first search and replays the route to check it really wins.
`Tilt --selftest` plays every level through the real game loop and animation.
`Tilt --shot out.bmp <level> [moves]` renders a screenshot.

## Adding levels

Levels are ASCII grids in `src/levels.h`:

```
#  wall        .  empty     P  start      X  exit
*  crystal     ^  spike     o  crumble    D L U R  gravity pads (down/left/up/right)
```

Run `tilt_solve` after editing to confirm the level is solvable and to see its par.

## License

MIT. See `LICENSE`.
