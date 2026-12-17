<div align="center">

<img src=".github/media/logo.png" alt="Sonic Advance 2 Redux" width="640">

### A native PC port of *Sonic Advance 2*: widescreen, new characters and new moves.
> **AI-assisted development:** This project was developed with assistance from AI coding tools.

<a href="https://github.com/KillerBunny12/Sonic-Advance-2-Redux/releases/latest"><img src="https://img.shields.io/github/v/release/KillerBunny12/Sonic-Advance-2-Redux?style=for-the-badge&color=FFC21A&label=version" alt="Latest version"></a>
<a href="https://github.com/KillerBunny12/Sonic-Advance-2-Redux/releases"><img src="https://img.shields.io/github/downloads/KillerBunny12/Sonic-Advance-2-Redux/total?style=for-the-badge&color=1B2C7A" alt="Downloads"></a>
<a href="https://github.com/KillerBunny12/Sonic-Advance-2-Redux/stargazers"><img src="https://img.shields.io/github/stars/KillerBunny12/Sonic-Advance-2-Redux?style=for-the-badge&logo=github&label=Give%20it%20a%20star&color=E0263A" alt="Give it a star"></a>
<a href="https://github.com/KillerBunny12/Sonic-Advance-2-Redux/issues/new"><img src="https://img.shields.io/github/issues/KillerBunny12/Sonic-Advance-2-Redux?style=for-the-badge&logo=github&label=Report%20an%20issue&color=FF7A1A" alt="Report an issue"></a>
<a href="https://x.com/AdvanceRedux"><img src="https://img.shields.io/badge/Follow-@AdvanceRedux-000000?style=for-the-badge&logo=x&logoColor=white" alt="Follow @AdvanceRedux on X"></a>

**[Download](https://github.com/KillerBunny12/Sonic-Advance-2-Redux/releases/latest)** ·
**[Features](#-features)** ·
**[Install](#-installing)** ·
**[Controls](#-default-controls)** ·
**[Build](#-building-from-source)**

</div>

---

Sonic Advance 2 Redux is a fan-made **native PC port** built on the
[SAT-R/sa2](https://github.com/SAT-R/sa2) decompilation.

<p align="center">
  <img src=".github/media/gameplay.webp" alt="Sonic Advance 2 Redux gameplay" width="720">
</p>

## ✨ Features

<table>
<tr>
<td width="50%" valign="top">

### 🖥️ Widescreen
Stages and menus redrawn to fill a 16:9 screen.

</td>
<td width="50%" valign="top">

### 🦔 New playable characters

</td>
</tr>
<tr>
<td valign="top">

### ⚡ New gameplay features
**Boost** · **Drop Dash** · **Peel Out**
<br>Each one optional and off by default.

</td>
<td valign="top">

### 🎨 Native display options
Fullscreen, window size, pixel-perfect or smooth scaling, scanlines and LCD filters.

</td>
</tr>
<tr>
<td valign="top">

### 🎮 Gamepad support
Plug in a controller and play, with rebindable buttons.

</td>
<td valign="top">

### 🌐 Online multiplayer
Play online with a friend, up to 2 players.

</td>
</tr>
</table>

## 📥 Installing

> [!IMPORTANT]
> You need to **dump your own Sonic Advance 2 (USA) cartridge** to a `.gba` ROM file.
> Redux gets all of its graphics, music and sound from it. No game files are provided here.

1. **Download** `Redux Launcher.exe` from the [latest release](https://github.com/KillerBunny12/Sonic-Advance-2-Redux/releases/latest).
2. **Run it**, choose your Sonic Advance 2 (USA) ROM and where to install.
3. **Press Install.** The launcher downloads the compiler and the code, builds the game (2–5 minutes) and opens.

| 💻 System | 💾 Disk space | 🌐 Internet |
| :---: | :---: | :---: |
| Windows 10 / 11, 64-bit | About 750 MB | For the install and updates |

> [!NOTE]
> The ROM is checked before installing: only the USA release is accepted
> (SHA1 `7bcd6a07af7c894746fa28073fe0c0e34408022d`). It's only read during setup and never copied anywhere.

## 🔄 Updating

**Redux Launcher** installs updates for you. It checks for new versions every time it opens, or press
**Updates** to check right away. Only what changed gets rebuilt, and your saves and settings are kept.

## 🎮 Default controls

| GBA | ⌨️ Keyboard | 🟢 Xbox | 🔵 DualSense (PS5) |
| :---: | :---: | :---: | :---: |
| **A** | `C` | A | ✕ Cross |
| **B** | `X` | B | ○ Circle |
| **L** | `S` | LB | L1 |
| **R** | `D` | RB | R1 |
| **Start** | `Enter` | ☰ Menu | Options |
| **Select** | `\` | ⧉ View | Create |
| **D-pad** | Arrow keys | D-pad / left stick | D-pad / left stick |

## 🔧 Building from source

The launcher does all of this for you. To build by hand on Windows:

1. Download and unpack [w64devkit](https://github.com/skeeto/w64devkit/releases) (x64) and open `w64devkit.exe`.
   Every command below runs in that window.
2. Download [SDL2-devel-2.30.3-mingw.zip](https://github.com/libsdl-org/SDL/releases/tag/release-2.30.3)
   and unpack it into `ext/` at the root of this repository, so you have `ext/SDL2-2.30.3/`.

<details>
<summary><b>🎮 The game</b></summary>

```sh
# 1. put the original assets into the tree, from your ROM (Sonic Advance 2, USA)
make -C tools/redux_extract
tools/redux_extract/redux_extract baserom.gba tools/redux_extract/data .

# 2. build (the helper tools in tools/ come prebuilt for Windows)
make PLATFORM=sdl_win32 CPU_ARCH=i386 PREFIX= REDUX_PREBUILT_TOOLS=1 -j8
```

This makes `sa2.sdl_win32.exe`. Copy it next to `ext/SDL2-2.30.3/x86_64-w64-mingw32/bin/SDL2.dll` and run it.

</details>

<details>
<summary><b>🚀 The launcher</b></summary>

```sh
sh tools/launcher/build.sh
```

This makes `tools/launcher/Redux Launcher.exe`, one file with the music, video and fonts inside.
Run it with `--dev` to install from a local `redux_src_test.zip` next to it instead of GitHub.

To cross-compile from Linux, use a MinGW-w64 compiler:

```sh
CC=x86_64-w64-mingw32-gcc WINDRES=x86_64-w64-mingw32-windres sh tools/launcher/build.sh
```

</details>

## 💙 Credits

| | |
| --- | --- |
| **[SAT-R](https://github.com/SAT-R)** | The Sonic Advance 2 decompilation this port is built on |
| **Shadow sprites** | [sprite sheet authors, to be added] |
| **Fonts** | Chakra Petch and Saira Condensed (SIL Open Font License) |
| **Libraries** | SDL2, stb, nanosvg, LZMA SDK, w64devkit |

## 📄 License

For the code and tools this project uses and their licenses, see [`THIRD_PARTY_LICENSES.md`](THIRD_PARTY_LICENSES.md).

## ⚖️ Legal

<sub>Sonic Advance 2 Redux is a non-commercial fan project. It is not affiliated with, endorsed by or
sponsored by SEGA or Sonic Team. <i>Sonic the Hedgehog</i>, <i>Sonic Advance 2</i> and all related characters
and assets are trademarks and © of SEGA. This repository contains no game assets; you need a legally
owned copy of the game to use it.</sub>
