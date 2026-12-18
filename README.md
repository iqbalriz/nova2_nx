<div align="center">

<img src="launcher/icon.jpg" alt="N.O.V.A. 2" width="160">

# nova2_nx

**N.O.V.A. 2 for Nintendo Switch**

An unofficial Nintendo Switch native wrapper for the 32-bit Android release of  
**N.O.V.A. 2: Near Orbit Vanguard Alliance** (Gameloft, 2011).

[![Nintendo Switch](https://img.shields.io/badge/Nintendo_Switch-Homebrew-E60012?style=for-the-badge&logo=nintendoswitch&logoColor=white)](#)
[![Version](https://img.shields.io/badge/Version-0.1.0-4C8BF5?style=for-the-badge)](#)
[![Architecture](https://img.shields.io/badge/AArch32-32--bit_Native-6A1B9A?style=for-the-badge)](#)
[![License: MIT](https://img.shields.io/badge/License-MIT-green.svg?style=for-the-badge)](LICENSE)

</div>

---

## About

`nova2_nx` is a native wrapper that runs the 32-bit ARM Android build of **N.O.V.A. 2 HD 1.0.5** (`com.gameloft.android.GAND.GloftN2HP`) on Nintendo Switch.

It loads the game's original `libnova2.so` (Gameloft's Glitch engine, OpenGL ES 2) and recreates what the game's Java side did: the OpenGL ES 2 context, the activity lifecycle, touch input, the sound output, the intro movie, the on-screen keyboard, the data folder, and the answers the game asks of a phone.

Because the Tegra X1 CPU in the Nintendo Switch natively supports 32-bit ARM (AArch32) execution, the game code runs **directly on the hardware at full native speed**, with no CPU emulation.

> [!NOTE]
> **No game code or assets are included in this repository or in the release.**  
> Users must supply their own legitimate copy of the game's APK and data folder.

---

## Features

- **Full Native Performance:** Runs natively on the Switch ARM Cortex-A57 CPU in AArch32 mode, at 60 frames a second.
- **Hardware-Accelerated Graphics:** OpenGL ES 2 via `mesa32` (Nouveau). The game's textures are AMD ATC (made for Adreno phones), which the Switch's driver does not take: each one is turned into the S3TC (DXT) format of the same size as it loads. A few of the game's shaders are corrected for Mesa as they are compiled.
- **Touchscreen & Controller Support:** Touch works as on mobile. On a controller the left stick is the on-screen move stick, the right stick turns the view, and the buttons press the game's fire, jump, special, reload and other buttons; R3 switches to a **virtual cursor** (A taps) for the menus. `buttons.txt` can move the buttons.
- **Sound:** The game's music and effects through the Switch's audio output.
- **Intro movie:** The intro (H.264 MP4) plays at the start (decoded by FFmpeg, LGPL). Any button or a touch skips it, and `intro_video = false` in `config.ini` turns it off.
- **SaltyNX overlays:** With [SaltyNX](https://github.com/masagrator/SaltyNX) installed, the frame rate and resolution show in Status Monitor and its forks (written by the android32 runtime's `rt_saltynx.c`).
- **Saves & HOME menu:** Progress and settings are saved in the game's own folder on the SD card; HOME and sleep pause and resume the game.
- **One NRO:** The game is a single 32-bit NRO (android32 v2): start it from Sphaira's Homebrew list, or make a HOME menu forwarder for it. Hold **+** and **−** together for a second to close it.

---

## Requirements

### For Players
- A Nintendo Switch running **Atmosphère** custom firmware.
- [Sphaira](https://github.com/NaGaa95/sphaira/releases) **1.1.3 or newer**, opened from its own forwarder (not from the Album or hbmenu): it starts 32-bit NROs.
- A copy of **N.O.V.A. 2 HD 1.0.5** for Android (`com.gameloft.android.GAND.GloftN2HP`), the APK with `lib/armeabi-v7a/libnova2.so` inside. The name of the APK does not matter.
- The game's data folder from an Android device: `gameloft/games/GloftN2HP` (about 800 MB; the APK does not contain the levels, graphics and sounds).

---

## Installation Guide

1. Download the latest release from the [Releases](../../releases) tab:
   - `nova2_nx_0.1.0.zip`
2. Copy the `switch/nova2_nx/` folder from the ZIP to the root of your SD card, so you get:
   ```text
   sdmc:/switch/nova2_nx/
   ```
3. Place your APK and your game data inside that folder:
   - `nova2_nx.nro` is already there (from the ZIP).
   - Copy your APK into `sdmc:/switch/nova2_nx/` (the name of the apk does not matter).
   - Copy your phone's `gameloft` folder into `sdmc:/switch/nova2_nx/` (it holds `games/GloftN2HP/`).
4. The final folder structure on your SD card must look like:
   ```text
   sdmc:/switch/nova2_nx/
   ├── nova2_nx.nro
   ├── your-game.apk
   └── gameloft/
       └── games/
           └── GloftN2HP/
               ├── GLVideo.mp4
               ├── actors.gla
               ├── levels.gla
               ├── location_001_DesertPlanet.gla
               ├── ...
               ├── menus.gla
               ├── sounds_hi.glza
               ├── sprites.gla
               ├── strings.gla
               └── weapons.gla
   ```
5. Launch **Sphaira** on your Switch:
   - Navigate to **Homebrew** › **N.O.V.A. 2** and start it, or
   - choose **Install Forwarder** there and launch the game from its HOME Menu icon.

> [!NOTE]
> The NRO is a 32-bit program: hbmenu cannot start it (it closes at once), and Sphaira opened from the Album shows `Nro32NeedsForwarder`. Install a forwarder for Sphaira itself (**Homebrew** › **sphaira** › **Options** › **Install Forwarder**) and open Sphaira from that HOME Menu icon, or start the game from its own forwarder.

To close the game, hold **+** and **−** together for a second (or use HOME › Close): it saves and returns to Sphaira, or to HOME when started from a forwarder.

The first start unpacks the game's library from the APK (a few seconds, with a progress bar; again only when the APK changes).

---

## Controls

| Input | Action |
| :--- | :--- |
| **Touchscreen** | Direct touch controls (identical to the mobile version) |
| **Left Stick** | Move (the on-screen move stick) |
| **Right Stick** | Turn the view; in cursor mode, move the cursor |
| **R3** | Switch between turning the view and the cursor (for the menus) |
| **A** | ACTIVATE (e.g. a mounted gun); in cursor mode, tap at the cursor |
| **ZR** | Fire |
| **B** | Jump |
| **L** | Use the special power (the lightning button) |
| **D-Pad ← / →** | Choose the special power (a swipe across its button) |
| **X** | Reload (a tap on the weapon icon) |
| **Y** | Next weapon (a swipe across the weapon icon) |
| **R** | Grenade |
| **ZL** | Leave a mounted gun |
| **− (Minus)** | The phone's Back key: pause, or back in a menu |
| **+ (Plus)** | The phone's Menu key |
| **+ and − held for a second** | Close the game |

### Changing the button places

`buttons.txt` is written to `sdmc:/switch/nova2_nx/` on the first start, every line commented out: they are the defaults for the `render_size` it was written with (delete it after changing `render_size`). Each line is `NAME x y` in an 800x480 picture of the screen, scaled to the game's `render_size`: while the button is held, a finger is held there. `NAME` is `A B X Y L R ZL ZR UP DOWN LEFT RIGHT MINUS PLUS`; `Y` and d-pad `LEFT`/`RIGHT` are swipes from their place (Y from its own, LEFT/RIGHT from L's). `JOY x y r` is the left stick on the game's move stick (a finger at `x,y`, pushed up to `r` pixels). A negative `x` turns a button off; `MINUS` and `PLUS` turned off are the phone's Back and Menu keys.

---

## Configuration

`config.ini` is written to `sdmc:/switch/nova2_nx/` on the first start. Changes apply the next time the game starts.

<details>
<summary>All options</summary>

| Section | Option | Values |
| :--- | :--- | :--- |
| `[game]` | `language` | `en` `fr` `de` `it` `es` `ja` `pt` `zh`: the phone language the game takes when it has no settings yet (after that its own Options decide) |
| | `intro_video` | `true` (default): play the intro. `false`: skip it |
| | `frame_rate` | `60` (default) or `30` |
| `[sound]` | `volume` | 0 to 100 |
| `[graphics]` | `render_size` | `854x480` (default), `1280x720`, `960x540`, `800x480`: the phone screen the game is told it has. The menus, loading screens and cutscene pictures are laid out for 854x480 and fill the screen only there |
| | `atc_textures` | `dxt` (default, the same size as the game's textures) or `rgba` (plain pictures, 4 to 8 times the memory) |
| `[controls]` | `touch_screen` | `true` / `false` |
| | `look_speed` | 1 to 10: how fast the right stick turns the view |
| | `invert_y` | `true`: the right stick looks down when pushed up |
| `[display]` | `resolution` | `auto`, `720`, `1080` |
| `[performance]` | `boost_cpu_when_loading` | CPU at 1785 MHz until the first picture |
| `[debug]` | `log_input`, `log_sound`, `log_file_access`, `gl_trace`, `log_java_calls`, `gl_selftest`, `boot_log_on_screen` | for bug reports |

</details>

If something goes wrong, `debug.log` and `crash.log` are written next to `config.ini`. For a bug report, turn on `log_input`, `log_sound` or `log_file_access` and send the log.

---

## Not in This Port

Multiplayer (online and local), Gameloft Live, the "more games" screen, the web browser and billing are switched off: the game's Java side answers as the full game on a phone with no network.

---

## Technical Notes

What the port changes in the game's own code as it loads (each one is checked first and left alone, with a line in `debug.log`, if the library is not the expected one):

- **SWP:** the engine's spin locks use the ARMv6 `SWP` instruction, which ARMv8 no longer has in 32-bit mode. Each of the 27 is replaced by a branch to an `LDREX`/`STREX` loop that does the same.
- **Dialog text:** the radio and briefing box is drawn for an 800-wide screen, while its text follows the real width; at 854x480 the text ran out of the box. Its place is corrected for the `render_size`.
- **Texture extension:** the engine reads `GL_EXTENSIONS` only so far, so the ATC extension it looks for is put first.

---

## Building from Source

### Prerequisites
- Linux (Ubuntu / Debian / Linux Mint recommended), or Windows with PowerShell
- **Docker**
- Git

> [!IMPORTANT]
> **On Windows, run `git config --global core.autocrlf false` before cloning.** With `autocrlf=true` the runtime's scripts and Makefiles are checked out with CRLF line endings and do not run in the Linux container.

### Build Instructions

1. **Clone the repository with submodules:**
   ```bash
   git clone --recursive https://github.com/iqbalriz/nova2_nx.git
   cd nova2_nx
   ```

2. **Pull the required Docker toolchains:**
   ```bash
   docker pull ghcr.io/vita2hos/devcontainer/vita2hos
   ```

3. **Set up `libnx32`, `mesa32` and `ffmpeg32`:**
   - Compile `libnx32` next to this folder (the build looks for `../libnx32/prefix`):
     ```bash
     git clone https://github.com/aks796/libnx32.git ../libnx32
     ../libnx32/build.sh
     ```
   - Download the prebuilt `mesa32` release into `portlibs32/`:
     ```bash
     tools/get_portlibs.sh
     ```
     (On Windows: `tools\get_portlibs.ps1`.)
   - Build `ffmpeg32` with H.264 (the intro; FFmpeg 7.1.1, LGPL, downloaded and checked by its script) and copy its `lib/` and `include/` into `portlibs32/` (all three libraries: `libavformat`, `libavcodec`, `libavutil`):
     ```bash
     git clone https://github.com/aks796/ffmpeg32.git ../ffmpeg32
     ../ffmpeg32/build.sh
     cp -rf ../ffmpeg32/prefix/lib ../ffmpeg32/prefix/include portlibs32/
     ```
     Without it the port builds and runs, but the intro is skipped.

4. **Compile the game NRO:**
   ```bash
   ./build.sh nro
   ```
   (On Windows: `.\build.ps1 nro`.) This makes `nova2_nx.nro`, the 32-bit game itself.

---

## Credits & Acknowledgments

- **Gameloft**: Original creators of the game. N.O.V.A. is a trademark of Gameloft.
- **[aks796](https://github.com/aks796)**: For the [`android32`](https://github.com/aks796/android32) runtime, [`libnx32`](https://github.com/aks796/libnx32), [`mesa32`](https://github.com/aks796/mesa32), and the [`flappybirdsfamily_nx`](https://github.com/aks796/flappybirdsfamily_nx) reference port this family of ports started from.
- **[aks796](https://github.com/aks796)** again, for [`ffmpeg32`](https://github.com/aks796/ffmpeg32) and the movie player of [`pvz_touch_nx`](https://github.com/aks796/pvz_touch_nx) (`pvz_video.c`, MIT), which `n2_video.c` is adapted from.
- **FFmpeg**: The MP4 demuxer and the H.264 and AAC decoders that play the intro (LGPL v2.1+, linked statically; source at ffmpeg.org).
- **[muhilhammau](https://github.com/muhilhammau)**: For the Gameloft ports (`shadow-guardian-nx`, `tintin-nx`, `9mm-nx`, `Backstab-NX`, `FAST5-NX`) whose findings helped this one.
- **[masagrator](https://github.com/masagrator)**: For SaltyNX and its NX-FPS shared block, which the overlays read.
- **[StevensND](https://github.com/StevensND)**: For documenting in [`nfsmw-nx`](https://github.com/StevensND/nfsmw-nx) how a homebrew program can feed SaltyNX's overlays; the android32 runtime's `rt_saltynx.c` (GPL-3.0) is a port of that template.
- **Andy Nguyen (TheOfficialFloW) & fgsfds**: Dynamic `.so` loader implementations.
- **xerpi**: For `vita2hos`, pioneer of AArch32 native execution on Switch.
- **Switchbrew**: For `libnx` and tools.
- **ITotalJustice**: For Sphaira.
- **Rich Geldreich**: For `miniz` (MIT), which reads the APK.

---

## License

This project's own source is licensed under the [MIT License](LICENSE). The released NRO also contains the android32 runtime's `rt_saltynx.c`, which is GPL-3.0 (a port of StevensND's nfsmw-nx SaltyNX template), so the NRO as a whole is distributed under the GPL-3.0; its full source is this repository with its `runtime` submodule.
The game is by Gameloft. This project is not affiliated with or endorsed by Gameloft or Nintendo.
