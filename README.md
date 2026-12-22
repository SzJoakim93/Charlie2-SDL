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

The level viewer loads one of the 36 decoded level maps using the archive
index, tile artwork, and palette embedded in the same unpacked executable, and
places Charlie on the level's start marker:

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
(`0x10`–`0x13`, `0x19`–`0x1f`) plus types `0x20`, `0x40`, `0x42`, `0x44`, `0x4e`,
`0x80`–`0x8c`, `0x8f`, `0xb0`–`0xcf`, and `0xfb`. Static-bank sprites animate; one-shot
objects currently stay on their first frame. Most objects are centered on
their cell. Springs (`0x20`) and bridges (`0x42`) use the spawn offsets and
direction arguments from `FUN_004d8158`, and they are drawn after both
background tile layers, as `FUN_004cd3e0` does for object layer 2:

* The type-`0x20` variant comes from the cell above: 0 and 3 are floor
  springs, 1 and 2 are wall springs that face left and right, and 7 is a
  ceiling spring. Variants 4–6 are ice blocks and are not drawn yet.
* A spring spawns partly inside its wall, floor, or ceiling and is then moved
  by the template's start velocity and acceleration with the tile collision of
  `FUN_004c9820` until it rests. Only the red pad then shows in front of the
  surface.
* A bridge (variant 0: 10 planks, variant 1: 14 planks) repeats its plank
  across the object box, as `FUN_004cb738` draws class-1 objects, and sags
  towards the middle. It does not yet dip under Charlie.

Springs, bridges, and moving platforms are not simulated yet, so Charlie
passes through them. Enemies and pickups are interactive; see [Enemies and
pickups](#enemies-and-pickups). When the level viewer exits, it prints the
occurrence count for each mapped object type to stdout.

Use **Left/Right** to walk, **Space** to jump, hold **Ctrl** to walk slowly
(the original's `ReverseAcc=TRUE` default), and press **Down** on a dive spot
in the water to dive. **Tab** switches to a free camera that pans with the
**Arrow keys** or **WASD** (hold **Shift** to move faster). **Page Up/Page
Down** change levels, **Home** restarts the level, and **Escape** or closing
the window exits. To load, decode, and render all levels without
entering the viewer, run:

```text
bin\Charlie2-SDL.exe --level 0 --self-test "F:\Program Files (x86)\Charlie II\charlie2-unpacked.exe"
```

### Recovered player logic

[`src/player.c`](./src/player.c) ports the duck's routines from the unpacked
executable. Positions and speeds are in quarter pixels, and one game tick is
14 ms, the original main loop's `GetTickCount` interval.

| Original | Port | Purpose |
| -------- | ---- | ------- |
| `FUN_004ecf10` | `player_find_start` | Column-major scan, after the animation columns, for the first cell whose descriptor byte 7 is `0xff` |
| `FUN_004e88b4`, `FUN_004e8ac0` | `player_init`, `player_place` | Copy the 0x58-byte profile at `0x4e85fc` and stand the duck on the cell's bottom center |
| `FUN_004e99d0` | `player_update` | Input, acceleration, friction, jumping, gravity, and tile collision |
| `FUN_004e93fc` | `slope_detect` | Slope geometry from collision bytes of `0x80` and above |
| `FUN_004d8158` (−1), `FUN_004d03cc` | `sequence_step`, `dive_warp` | Dive and re-emerge sequences, and the jump to the paired exit |
| `FUN_004ec0b4` | `player_animate`, `player_draw` | Animation timers and frame drawing |
| `FUN_004e8c10` | `player_camera` | Camera that follows the duck |

The profile starts with 22 little-endian 16-bit values: camera margins, the
input period (3 ticks), acceleration, friction, gravity (1), jump speed (23),
maximum walking speed (8 + 4 when running), and maximum falling speed (24).
Eleven pointers to animations follow. An animation is a list of 12-byte
frames: duration, width, height, signed y offset, hitbox width, hitbox
height, flip flag, padding, and a pixel pointer. A duration of 0 ends the
list. The art faces left. A frame is drawn mirrored when the facing XOR the
flip flag is 0.

Descriptor byte 6 holds the collision flags: 1 is a floor, 2 and 8 block
movement to the right and to the left, and 4 is a ceiling. Values of `0x80`
and above are slopes. Byte 7 holds the special types the player uses:

| Type | Effect |
| ---- | ------ |
| `0xf5`, `0xf7` below | Water surface: Charlie floats and swims (state 6) |
| `0xf4`, `0xf6` | Dive spot. The cell above holds the channel number. Pressing Down dives to the opposite marker (or `0xf2`) on the same channel |
| `0xfa` | Underwater zone (slower movement, swim-jumps) |
| `0xf0` | Deadly. The port restarts the level because the death sequence is not implemented yet |
| `0xec` | Small bounce |

Not ported yet: moving platforms and springs, conveyors and tubes
(`0x50`–`0x54`), wrap-around teleports, the slippery-level flag, sounds,
and particles.

### Enemies and pickups

[`src/objects.c`](./src/objects.c) ports the duck-versus-object contact of
`FUN_004c8488`. Every object template is 0x3e bytes long. Besides the box size
(bytes 1 and 2), the start velocity (bytes 6 and 7), and the acceleration
(bytes 3–5), a template holds two contact records and a score kind:

| Bytes | Record | Used when |
| ----- | ------ | --------- |
| `0x23`, `0x24`, `0x25` | Side: message, argument, next template | Any other overlap |
| `0x29`, `0x2a`, `0x2b` | Top: message, argument, next template | The duck falls faster than the object, its feet stay above the object's middle, and the record is not empty |
| `0x3d` | Score kind | Scored when the object switches to its next template (`FUN_004c8214`) |

The level viewer turns every enemy and pickup cell (score kind other than 0)
into an object. The object's box sits where the cell draws its sprite. Each
14 ms tick, before the duck moves, the duck's hitbox from its current frame
(`FUN_004c8434`) is tested against every object:

* **Enemies** (`0x80`–`0x8c`, kind 8) send message 6 on side contact: the duck
  loses a hit unless it is still blinking. After a hit it blinks for the
  profile's 105 ticks and skips drawing on odd ticks, as `FUN_004ec0b4`
  does. A new game has two hits to spare (`FUN_004be210`), so the third hit
  kills. Stomping sends message 5, which bounces the duck by half its falling
  speed plus the profile's spring value and the record's signed argument.
  The enemy then becomes an upside-down copy that jumps up (vy −10) and falls
  out of the level. Enemies `0x85`, `0x89`, `0x8a`, and `0x8c` also send
  message 6 from above, so stomping them hurts, as in the original. Kills
  score 100, 150, 200, and so on while the duck stays in the air. From the
  tenth kill in a row, each kill scores 550 and also restores a hit (+500
  points), or adds 1000 points if no hit is missing.
* **Pickups** have only a side record with no message, so any contact turns
  them into a one-shot sparkle that is removed when its animation ends. Gems
  (`0x10`–`0x13`, kinds 1 and 2) score 50 or 100. The letters C-H-A-R-L-I-E
  (`0x19`–`0x1f`, kinds `0x11`–`0x17`) score 100 and are recorded.

The title bar shows the hits left, the score, and the gems collected. Dying
or pressing **Home** restarts the level and brings back every object. Enemies
do not move yet, and invincibility power-ups are not implemented.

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
are assigned to them. Run `mingw32-make test` to check the archive parsers,
tile-record decoder, and player physics.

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
