# Third-party software and services

This project is a PC port of the community decompilation of *Sonic Advance 2* (SAT-R/sa2, https://github.com/SAT-R/sa2).
This file lists everything that was NOT written for this port and under which terms it is used.
It is informational and is not legal advice.

| Component | Where it is used | License |
|---|---|---|
| SDL2 2.30.3 | Linked statically into the Windows `.exe` | zlib |
| gameplaySP renderer (`src/platform/shared/video/gpsp_renderer.cc`) | Compiled into the `.exe` | GNU GPL v2 or later |
| LLVM / mingw-w64 runtime (llvm-mingw 20240619, UCRT) | Parts linked into the `.exe` by the compiler | Apache-2.0 with LLVM exceptions; mingw-w64: ZPL / public domain / permissive |
| pret tools: gbagfx, preproc, scaninc, mid2agb, aif2pcm | Build time only (not in the `.exe`) | MIT (see below) |
| gbafix | Build time only | GNU GPL v3 (`tools/gbafix/COPYING`) |
| stb_vorbis | Compiled into the game `.exe` and the launcher | Public domain or MIT |
| LZMA SDK, stb_truetype, stb_image, nanosvg, sinfl | Compiled into `Redux Launcher.exe` (`tools/launcher/third`) | Public domain / MIT / zlib (see section 8) |
| Chakra Petch, Saira Condensed fonts | Embedded in `Redux Launcher.exe` | SIL Open Font License 1.1 |
| w64devkit 2.12.0, SDL2 2.30.3 (MinGW package) | Downloaded by the launcher onto the player's PC to build the game; not part of this repository | w64devkit: Unlicense (its GCC, binutils and make are GPL); SDL2: zlib |
| Sonic Advance 2 game code and data | Everything the game does and shows | © SEGA / Sonic Team. NOT licensed |
| Google STUN server, Firebase Realtime Database, Windows WinHTTP | Network services used by the online mode | Their own terms of service (see below) |

## 1. SDL2 (zlib license)

Simple DirectMedia Layer
Copyright (C) 1997-2024 Sam Lantinga <slouken@libsdl.org>

This software is provided 'as-is', without any express or implied
warranty.  In no event will the authors be held liable for any damages
arising from the use of this software.

Permission is granted to anyone to use this software for any purpose,
including commercial applications, and to alter it and redistribute it
freely, subject to the following restrictions:

1. The origin of this software must not be misrepresented; you must not
   claim that you wrote the original software. If you use this software
   in a product, an acknowledgment in the product documentation would be
   appreciated but is not required.
2. Altered source versions must be plainly marked as such, and must not be
   misrepresented as being the original software.
3. This notice may not be removed or altered from any source distribution.

Source: https://github.com/libsdl-org/SDL (release-2.30.x). Static linking is allowed by the SDL project
(https://wiki.libsdl.org/SDL2/FAQLicensing). SDL's own source tree also contains a few small files under other
permissive licenses; they are listed in SDL's repository and travel with its source.

## 2. gameplaySP renderer (GPL v2 or later)  -  IMPORTANT

`src/platform/shared/video/gpsp_renderer.cc` is derived from gameplaySP:

    Copyright (C) 2006 Exophase <exophase@gmail.com>
    Copyright (C) 2023 David Guillen Fandos <david@davidgf.net>
    Modified to fit the SA2 codebase (freshollie - 2026)

It is licensed under the GNU General Public License, version 2 or (at your option) any later version
(https://www.gnu.org/licenses/old-licenses/gpl-2.0.html). Because this file is compiled into the game executable,
anyone who distributes the executable must do it under GPL-compatible terms, which means: give the recipients the
corresponding source code of the program (this source tree), keep the copyright notices, and do not add restrictions
on top of the GPL. The Windows `.exe` is therefore best published together with a link to (or copy of) this source.

## 3. Compiler runtime (statically linked)

Built with llvm-mingw 20240619 (https://github.com/mstorsjo/llvm-mingw).
- LLVM / clang / compiler-rt / libc++ / libunwind: Apache License 2.0 with LLVM Exceptions (the exception removes the
  attribution requirement for binary distributions). Text: https://llvm.org/LICENSE.txt
- mingw-w64 C runtime and headers: mostly Zope Public License 2.1 and public domain, with some BSD/ISC-style parts.
  Text: https://github.com/mingw-w64/mingw-w64/blob/master/COPYING

## 4. Build tools (MIT)

The pret/decomp tools in `tools/` are used only to build the game data and are not part of the executable:

    Copyright (c) 2015, 2016 YamaArashi          (gbagfx, preproc, scaninc, mid2agb)
    Copyright (c) 2016 huderlem, (c) 2005, 2006 Marco Trillo   (aif2pcm)

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated
documentation files (the "Software"), to deal in the Software without restriction, including without limitation the
rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit
persons to whom the Software is furnished to do so, subject to the following conditions: The above copyright notice and
this permission notice shall be included in all copies or substantial portions of the Software.
THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE
WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR
COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR
OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.

The full texts are in `tools/*/LICENSE`. `tools/gbafix/COPYING` is GPL v3.
Prebuilt Windows copies of these six tools (`tools/*/*.exe`) are included so the launcher can build the game without
compiling them; they are built from the sources next to them, under the same licenses.

## 5. The game itself

Sonic Advance 2 is © SEGA / Sonic Team / Dimps. The decompilation (SAT-R/sa2 and the community that built it, see the
Credits in README.md) contains no license grant for the original game's code, graphics, music or sound, and this port does
not either. The executable built from this tree embeds game data; do not publish it. Publish only source code and build
instructions, and let each person build it from a legally obtained ROM.
The Chao-screen and VS-screen backgrounds and the widescreen menu pictures are redrawn/derived from the game's art and carry the
same restriction.

## 6. Network services used by the online mode (no code is copied from them)

- Google public STUN server (`stun.l.google.com:19302`) - only to learn the player's public address (RFC 5389, implemented in
  `src/platform/pret_sdl/port_net.c`). Used under Google's public-service terms; can be replaced with `SA2_STUN=host:port`.
- Google Firebase Realtime Database, through its REST API - only to exchange the two players' addresses for a few seconds.
  Subject to the Firebase terms of service (https://firebase.google.com/terms); the database URL can be changed with
  `SA2_FIREBASE_URL`. Gameplay data does not go through it: it goes directly between the two players over UDP.
- Windows WinHTTP and Winsock - operating-system APIs, loaded at run time.

## 7. Code written for this port

The port layer (`src/platform/pret_sdl/*`, `include/platform/*`) and the online mode (`port_net.c`, `online_menu.c`)
were written for this project. Their license is chosen by the project owner; if the executable is distributed, they
must be compatible with section 2 (GPL v2 or later).

## 8. Redux Launcher (`tools/launcher`)

The launcher is written for this project. It compiles in these libraries (texts at the top of each file in
`tools/launcher/third/`):

- **LZMA SDK** 18.05 by Igor Pavlov (unpacks the downloaded compiler): public domain. https://www.7-zip.org/sdk.html
- **stb_truetype**, **stb_image** and **stb_vorbis** by Sean Barrett: public domain or MIT, at your option.
- **nanosvg** / **nanosvgrast** by Mikko Mononen (icons): zlib license. Copyright (c) 2013-14 Mikko Mononen.
- **sinfl** by Micha Mettke (zip decompression): MIT or public domain, at your option. Copyright (c) 2020-2023 Micha Mettke.
- **SDL2** 2.30.3, linked statically: zlib license (section 1).

Embedded fonts, under the SIL Open Font License 1.1 (full texts in `tools/launcher/res/`):

- **Chakra Petch**: Copyright 2018 The Chakra Petch Project Authors (`OFL.txt`).
- **Saira Condensed**: Copyright 2016 The Saira Project Authors, with reserved font name "Saira" (`OFL-SairaCondensed.txt`).

At install time the launcher downloads, onto the player's own PC, **w64devkit** 2.12.0 by Christopher Wellons
(https://github.com/skeeto/w64devkit, Unlicense; it bundles GCC, binutils and GNU make under the GPL and mingw-w64
under its own permissive licenses) and **SDL2** 2.30.3 for MinGW. They are fetched from their official GitHub releases
and are not redistributed by this repository.

The launcher's background video and music (`tools/launcher/res/background.mp4`, `intro.ogg`, `loop.ogg`) show footage
of the game, so they carry the same restriction as section 5.

## stb_vorbis (Ogg Vorbis decoder)
`src/platform/pret_sdl/stb_vorbis_impl.c` is stb_vorbis v1.22 by Sean Barrett, public domain (or MIT, at your option). Used to play the optional SONIC.EXE fight music (`addon music/*.ogg`).

## SONIC.EXE sprites

The SONIC.EXE boss sprites (`include/platform/port_exesheet.h`) come from the fan spritesheet "2011 X Advanced Sprites" by TheSonicPrime, free to use: https://www.deviantart.com/thesonicprime/art/2011-X-Advanced-Sprites-966437133

## SHADOW sprites

The character art of SHADOW (the picture on the character select, `src/platform/pret_sdl/port_shadow_img.h`, and the in-game frames in `src/platform/pret_sdl/port_shadow_anim.h`) comes from the sprite sheet "Ultimate Shadow (Sonic Battle Advance) Sprite Sheet" by Blitz215: https://www.deviantart.com/blitz215thespriter/art/Ultimate-Shadow%28Sonic-Battle-Advance%29Sprite-Sheet-865112927

The sheet itself credits these sprite editors (transcribed from the credits box of the sheet, the spelling may differ slightly): TuffTony, HeiseiGoji91, DoubleSAnimations, ColdFan, Yagoshi, PicsandPixels, Destro-the-Dragon, XFireMHDev, LucarioShirona, Jmkrebs30, Shadefalcon, RnR, KuraiDarknessZX, Sonikku997, BlakeYagami, MyPicts, Ormentis/Blade-Swipe, Delvallejoel, ParrishBroadnax, TaymenTheHedgehog, TrueBladEdge, Nova The Hunter, MarnicX, Flare T.H, Fireant, SuperDarkShadic, SagaHanson25, Blitz215, CosmicSG, SorairoDJ, KonicFighter14/Joineth, Rock-Blade/Chaos-User, Facundogomez, Bar-Kun, Retro-Red, LeaoZX, SilverX219, Uberhawg, King-Atreyu, Q-T-D, PixelPower23, BaysenAhiru427, shadowpry, BlackZero24, Next-Gen-Jay, PhoenixFireWolf12 and TVGE2. The palette on the sheet is credited to Blitz215 (original Sonic Battle palette, hue-shifted).

Besides the Blitz215 sheet above, the SHADOW frames and HUD pieces also use these fan sprite sheets. Each is used as its authors ask (credit given here); none of them is licensed by SEGA:

- **Run cycle (the run frames in `port_shadow_anim.h`)**: "v2" sprite sheet by rushedadventurefan (the link was not recorded when the sheet was added; the author's name is as it appeared on the sheet).
- **"Shadow The Hedgehog Advance I Sprite Sheet BETA v0.2"** by Taymen The Hedgehog, with sprites originally by Domenico: https://www.deviantart.com/taymenthehedgehog/art/Shadow-Advance-1-Sprite-Sheet-BETA-915328682
  Used for the tumbling frames in the tubes and for SHADOW's head in the lives counter. Its terms of use ask to credit Domenico, Taymen The Hedgehog and the others listed on the sheet: Kevin Huff, Daniel Sidney, Ren Foxx Ramo, n-finity, Syn The Fox, Flare, Knuckio, Moe, Shadow_91 and CyberShadow. Shadow the Hedgehog and Sonic Advance are owned by SEGA / Sonic Team.
- **"Shadow Advance SB Color Palette Sprites"** by Phantom644 (Shadow333's "Shadow the Hedgehog" sheet): https://www.deviantart.com/phantom644/art/Shadow-advance-SB-Color-pallette-sprites-724135895
  Used for the pose where SHADOW hangs from a bar or pole and for the back-view frames. The sheet credits: Shadow = SEGA; sprites ripped by Ryu and shadow333; Shadow Advance / Sonic Battle colour palette remade by Seth644; the SMBZ Shadow by Mark Haynes, remade by jmkrebs30. It asks to give credit if used.
