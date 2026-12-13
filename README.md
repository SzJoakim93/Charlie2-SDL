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

### Recovered level viewer

The free-camera viewer loads one of the 18 decoded level maps using the archive
index, tile artwork, and palette embedded in the same unpacked executable:

```text
bin\Charlie2-SDL.exe --level 0 "F:\Program Files (x86)\Charlie II\charlie2-unpacked.exe"
```

By default, the archive is read from `bin\Data\data.dat` relative to the
current working directory. Use `--data <path>` to specify another archive.
Map records are decoded as row-major 16-bit cells. Each cell's low 15 bits
index an 8-byte descriptor in that level's auxiliary record. Bit 15 is
excluded from the lookup and affects the game's animation state. The loader
checks that every cell index fits the descriptor table. The original game
transposes the map when it copies it to its runtime buffer, but the viewer
keeps the serialized order and accesses cells as `y * width + x`. It draws the
recovered graphic layers and overlays object art for collectibles and letters
(`0x10`–`0x13`, `0x19`–`0x1f`) plus types `0x40`, `0x42`, `0x44`, `0x4e`,
`0x80`–`0x8c`, `0x8f`, `0xb0`–`0xcf`, and `0xfb`. Static-bank sprites animate; one-shot
objects currently stay on their first frame, and object placement is
cell-centered rather than simulating the game's offsets or behavior. There is
no gameplay simulation yet. When the level viewer exits, it prints the
occurrence count for each mapped object type to stdout.

Use **Arrow keys** or **WASD** to pan, hold **Shift** to move faster, **Page
Up/Page Down** to change levels, **Home** to reset the camera, and **Escape**
or close the window to exit. To load, decode, and render all 18 maps without
entering the viewer, run:

```text
bin\Charlie2-SDL.exe --level 0 --self-test "F:\Program Files (x86)\Charlie II\charlie2-unpacked.exe"
```

### `data.dat` record structures

The archive is 177 consecutive records. Its 8-byte little-endian index entries
(`offset`, `stored_size`, `checksum`) are embedded in the matching unpacked
executable, not in `data.dat`. The C definitions and safe views for confirmed
record types are in [`src/data_file.h`](./src/data_file.h); their parser
functions are in [`src/data_file.c`](./src/data_file.c). The views for decoded
maps and images expect the custom stream decoder's output, not stored bytes.
The archive reader and decoder are not yet connected to the sprite preview.

Confirmed record families:

| Record IDs | C representation | Recovered structure |
| ---------- | ---------------- | ------------------- |
| 0, 176 | `DataArchiveMarker` | 10-byte `CHARLIE II` marker |
| 1 | `DataByteSpan` | 47-byte copyright text |
| 4 | `DataIndexedRasterView` | 172×223 8-bit raster after decoding |
| 76–129 | `DataLevelHeader`, `DataLevelMapView`, `DataByteSpan` | 18 three-record level bundles: a 6-byte little-endian header, a decoded 16-bit cell map, and length-delimited auxiliary data |
| 134 | `DataIndexedRasterView` | 256×64 8-bit raster after decoding |
| 135–153 | `DataMidiFileView`, `DataMidiTrackView` | Standard format-1 MIDI headers and `MTrk` chunks |
| 154–175 | `DataIndexedImageView` | 256 RGB palette entries followed by a 320×200 indexed raster |

`DataLevelHeader` calls the two dimensions `axis0_count` and `axis1_count`.
The first dimension varies fastest in the decoded record stream. The original
game stores the map transposed in its runtime buffer, but the decoded C view
retains serialized order and maps `(x, y)` to `y * axis0_count + x`. The SDL
level loader checks that every decoded cell indexes an 8-byte auxiliary
descriptor. Records 2–3, 5–75, and 130–133 have not yet been structurally
decoded and deliberately remain `DATA_SEGMENT_UNCLASSIFIED`; no guessed layouts
are assigned to them. Run `mingw32-make test` to check the archive parsers and
tile-record decoder.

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
