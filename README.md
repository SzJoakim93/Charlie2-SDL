# Charlie 2 SDL

**2026/11/11 — SzJoakim93**

Charlie 2 SDL is an SDL port of **Charlie 2** by Wiering Software Software using Ghidra and Github copilot.

![Screenshot](screenshots/Charlie 2-1.png)

## Status

* There is no public release yet.

## ToDo
* Asset loader
* Base gameplay elements
* Menu implementation
* Sound effects
* Music (maybe playing ogg files only)
* Expansion pack compatibility

## Usage

### Recovered sprite preview

The current SDL build previews the recovered indexed sprites in profile 5
(ten mapped sprites), not the playable game yet. Pass the unpacked executable
used during Ghidra analysis:

```text
bin\Charlie2-SDL.exe --profile 5 "F:\Program Files (x86)\Charlie II\charlie2-unpacked.exe"
```

Omit `--profile 5` to use the same default, or select any profile from 0 to 17.
Profile 0 shows the original single-sprite example. Sprites use the recovered
palette and transparent pixels and are enlarged 2x. Press **Escape** or close
the window to exit. The preview uses virtual addresses from this unpacked
executable, so the packed original or a different game build will not work.

For a headless surface/blit check, add `--self-test` before the executable path.

### Run the game

Before running the game, copy the following asset files from the original game into the root folder or the `Data` folder:

* `data.dat`
* `*.ogg` files
* `PROGRESS.SAV `
* `HIGHSCORES.SAV`
* `CHARLIE2.INI`

Then start the game:

* **Windows:** Run `Charlie2-SDL.exe`
* **Linux:** Run `./Charlie2-SDL`

### Controls

The game supports both keyboard and gamepad input.

| Keyboard     | Gamepad            | Action                                                           |
| ------------ | ------------------ | ---------------------------------------------------------------- |
| Space        | Button A           | Jump                                                             |
| Left / Right | D-pad / left stick | Move left / right                                                |
| Down         | D-pad / left stick | Dive into the water                                              |
| Ctrl         | Button X           | Sprint / Slow down (depends on ReverseAcc in SETTINGS.INI)       |
| Y            | Button Y           | Hit                                                              |
| Escape       | Start              | Open the pause menu                                              |

> **Note:** Gamepad button names may vary depending on the device. See the SDL joystick mapping below for the exact button numbers.

## Building

### Windows

1. Clone the repository.
2. Download a 32-bit MinGW toolchain:

   * [WinLibs](https://winlibs.com/#download-release)
   * Choose the MSVCRT runtime.
   * For retro computers, use MinGW 4.7.1:
     [MinGW 4.7.1](https://sourceforge.net/projects/mingwbuilds/files/host-windows/releases/4.7.1/32-bit/threads-win32/dwarf/)

     This is the last version that supports Windows 95.
3. Extract MinGW.
4. Download the SDL 1.2 development package:
   [SDL 1.2.15 for Windows](https://libsdl.org/release/SDL-1.2.15-win32.zip)
5. Copy the `include/SDL` folder into `MinGW/include` (copy the entire `SDL` folder, not only its contents).
6. Copy the contents of the SDL `lib` directory into `MinGW/lib`.
7. Copy `bin/SDL.dll` into the bin directory of the repository.
8. Open a command prompt in the repository root.
9. Run:

```bash
mingw32-make
```

10. Start the game with:

```text
cd bin
Charlie2-SDL.exe
```

### Linux

1. Clone the repository.
2. Install GCC if it is not already installed:

```bash
sudo apt-get update
sudo apt install gcc
```

3. Install make if it is not already installed:
```bash
sudo apt install make
```

4. Install the SDL 1.2 development libraries:

```bash
sudo apt install libsdl1.2-dev
```

5. Navigate to the repository root.
6. Build the game:

```bash
make
```

7. Run the game:

```bash
./bin/Charlie 2-SDL
```

## SDL Joystick Controls

The SDL 1.2 port uses the first connected joystick or gamepad.

The D-pad or left analog stick can be used to control movement. These inputs are mapped to the corresponding arrow-key controls.

Joystick buttons are mapped as follows:

| Button | Keyboard |
| ------ | -------- |
| 0      | Space    |
| 1      | Ctrl     |

Button numbering follows the SDL 1.2 joystick API and may vary depending on the device and driver.

## Original Game Assets

The original game assets are **not included** in this repository. You must provide them from your own copy of the original MS-DOS game.

Please do not redistribute copyrighted game assets with this project.
