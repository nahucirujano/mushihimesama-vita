# Mushihimesama for PlayStation Vita

<img width="3072" height="4096" alt="IMG_20261127_235545" src="https://github.com/user-attachments/assets/74d1b731-3e44-400a-89bd-ed754c4ee6ee" />

An unofficial PlayStation Vita port of iOS **Mushihimesama** (Bug Princess, CAVE, 2011, version 1.0.8).

The port runs the original iOS game code on the Vita through a custom loader that recreates the parts of iOS the game needs. It runs at 60 FPS on a stock Vita, without overclocking or plugins. You can play in landscape (YOKO) with physical buttons and side wallpapers, or in portrait (TATE) with the touch screen, just like on the iPhone, or with buttons. It also includes an Options Menu styled after the PC version, together with two arranged soundtracks as optional stage music (with your own MP3s), separate highscores for every difficulty, mode and ship type, an optional Unlock All and a LiveArea manual.

> This project contains **no game files**. You need your own copy of the iOS game.

## Features

<p align="center">
  <img width="255" alt="shot_007" src="https://github.com/user-attachments/assets/71dd7dae-963f-474e-a230-92197f75fb83" />
  <img width="255" alt="shot_001" src="https://github.com/user-attachments/assets/29d8f895-cc47-4c03-8c4f-0fefeb6cf019" />
  <img width="255" alt="shot_012" src="https://github.com/user-attachments/assets/e1f06f88-c481-47ae-a445-0c0900302d84" />
</p>

- **Full Game:** Original, Maniac and Ultra, in All Stages and Score Attack, with every stage, boss and the epilogue.
- **60 FPS** without overclocking: the CPU runs at 444 MHz during play and while loading, and at 333 MHz in the menus. 444 MHz is an official Vita clock speed: no plugins are needed. The GPU stays at its default 166 MHz.
- **YOKO (landscape):**
  - Physical controls that move Reco at the arcade game's own speeds for each ship type.
  - The playfield is zoomed to fill the screen height for the whole run, including pause, Continue, Game Over and the epilogue.
  - 7 side wallpapers, switchable with **SELECT + R**, plus a menu bezel.
- **TATE (Portrait):** turn the Vita either way (**SELECT + L**) and play with the touch screen, with the whole game screen and its touch icons, as on the iPhone, or with buttons: the Vita's stick and d-pad turn with the screen, and a Bluetooth controller works held upright. A portrait bezel is shown above and below the game.
- **Options Menu** (press **SELECT**), styled after the PC version's controller screen:
  - Assign Shot, Bomb, Full Auto, Auto Shot and Rapid Shot to any of × ○ □ △ L R.
  - Set Rapid Shot's Trigger Time and Interval. This allows the **Super Shot** (hold Full Auto and Rapid Shot together).
  - **UNLOCK ALL:** every mode and stage open and the highest credit level, after restarting the game. Your save is never changed: turning it OFF gives your real progress back.
  - **HIGHSCORES:** the best All Stages score of each difficulty, mode and ship type, with where the game ended (Stage n, Sn Boss, S5 Boss1, S5 Boss2 or ALL) and the date. **L / R** change the difficulty, **Left / Right** the mode, **△** resets.
  - **STAGE MUSIC:** choose Normal, Matsuri or Arrange for each track (see [Stage Music](#stage-music-optional)).
- **Separate Highscores:** the game itself keeps one record per mode. The port keeps one per difficulty, mode, ship type (chosen at the start of the game) and course (All Stages or each Score Attack stage), and the game's own Course Select screen shows the record of the combination you chose. Only the first credit counts, as in the arcade rankings: what you score after a continue is not recorded, so ALL means a 1CC.
- **Stage Music:** like the PC version, the music of every stage, boss, stage clear and the ending can be replaced with the *Cave Festival ver1.5* (Matsuri) or *Special Arrange* (Arrange) albums, track by track, with seamless loops. You need your own MP3s of those albums.
- **Touch screen always works.** In YOKO and TATE, the on-screen touch icons hide while you use the buttons or a controller and come back when you touch the screen.
- **Menus with buttons:** an on-screen pointer, moved with the stick or d-pad, plus shortcuts for Pause, Continue and Quit.
- **Bluetooth controllers** through plugins (see below).
- **LiveArea Manual:** 9 pages covering controls, ship types, items, modes and scoring.
- **Screenshots:** **L + R + SELECT** saves a PNG to `ux0:data/mushihimesama/shots/`.

## Controls

<p align="center">
  <img width="255" alt="shot_010" src="https://github.com/user-attachments/assets/ddc64772-274b-4da2-9c3d-b1deb7fcc4b2" />
  <img width="255" alt="shot_009" src="https://github.com/user-attachments/assets/3066d433-5364-48c9-932b-5da2a0e54f56" />
  <img width="255" alt="shot_011" src="https://github.com/user-attachments/assets/eab3ccdb-4324-40c6-bf80-f46911723c20" />
</p>

Default buttons. All of them except START and SELECT can be changed in the Options Menu.

| Button | In play |
|---|---|
| Left stick / D-pad | Move |
| × | Shot (hold: focused shot / laser) |
| ○ | Bomb |
| □ | Full Auto |
| △ | Auto Shot on / off (the iOS automatic fire) |
| R | Rapid Shot |
| START | Pause |
| SELECT | Options Menu (if you are playing, the game is paused first) |
| SELECT + R | Next wallpaper (1–7, OFF), YOKO only |
| SELECT + L | Screen: YOKO → TATE 1 → TATE 2 |
| SELECT + △ | TATE: turn the Vita's stick and d-pad with the screen, or not (see below) |
| L + R + SELECT | Screenshot |

| Screen | Buttons |
|---|---|
| Menus | Stick or d-pad: move the pointer. The first × shows it, the next × touches where it points. Hold × and move to drag. |
| Pause | START or ○: Resume. ×: pointer on Quit, × again to choose it. |
| "Quit Game?" | ×: Yes. ○: No. |
| "Continue?" | START or ×: Yes. ○: No. |
| Stage results | ×: next. |

- **TATE 1:** the Vita is turned right, with the d-pad on top. **TATE 2:** the Vita is turned left.
  - Move Reco by dragging anywhere on the screen.
  - The Vita's own **left stick and d-pad are turned with the screen**: up moves Reco up on the screen. × ○ □ △ are not turned; assign them as you like in the Options Menu.
  - A **Bluetooth controller** added by a plugin as an extra controller is never turned, so it works as expected when held upright.
  - If your plugin merges the controller into the Vita's own buttons and Reco moves sideways when you push up, press **SELECT + △** once to stop turning the stick and d-pad (and again to turn them back). The choice is saved.
- **Auto Shot** starts **ON in TATE** (as on the iPhone) and **OFF in YOKO**. Changing the screen orientation also resets the Open / Close touch icon. This way, a laser left on by touch play never stays stuck after you switch to buttons.
- **Rapid Shot** presses Shot for *Trigger Time* frames and releases it for *Interval* frames, over and over. The default (3 / 2) suits S-Power. For W-Power and M-Power, try 1 / 2 or 2 / 3.
- Settings are saved in `ux0:data/mushihimesama/` (`options.txt`, `orient.txt`, `bezel.txt`); the highscores in `records.dat`.

## Requirements

<p align="center">
  <img width="255" alt="shot_012" src="https://github.com/user-attachments/assets/911785e0-f07b-4e2d-9f3c-a701859b85bb" />
  <img width="255" alt="shot_008" src="https://github.com/user-attachments/assets/6945bf06-81b6-41e8-beb2-845b57a8d16a" />
  <img width="255" alt="shot_013" src="https://github.com/user-attachments/assets/d7f07562-a637-483b-917a-02da1a5ca7e3" />
</p>

- A PlayStation Vita with HENkaku / h-encore / Ensō. Tested on PCH-2000 and PCH-1000, both on firmware 3.60 with Ensō.
- **kubridge v0.3.1 Hotfix** installed (`ur0:tai/kubridge.skprx` listed under `*KERNEL` in `ur0:tai/config.txt`).
- **libshacccg.suprx** extracted to `ur0:data/` (required by vitaGL).
- Your own copy of **Bug Princess 1.0.8 for iOS** (`.ipa`). The game executable inside it must be decrypted.
  - Apps downloaded from the App Store are locked to the Apple account that bought them (FairPlay encryption), and that locked code cannot run on the Vita.
  - The port checks this on first launch and tells you if your copy is encrypted or a different version.

## Installation

<p align="center">
  <img width="255" alt="IMG_20261128_000125" src="https://github.com/user-attachments/assets/91e227ba-b5da-47e9-8658-a1af50051a42" />
  <img width="255" alt="IMG_20261128_000441" src="https://github.com/user-attachments/assets/7bb6285c-d4a3-4ff4-ac20-2b9249a36919" />
  <img width="255" alt="IMG_20261128_000222" src="https://github.com/user-attachments/assets/3e0308d9-a7dd-48af-845b-f27e5f8ee5cc" />
</p>

No PC tools are needed: the port prepares the game files by itself on the first launch.

1. **Extract the IPA.** It is a ZIP file: rename it to `.zip` if needed and extract it. Inside, open `Payload/mushihime1AC.app/`.
2. **Copy the game data.** Copy the whole contents of `mushihime1AC.app/` to `ux0:data/mushihimesama/app/` on your Vita (for example with VitaShell over USB or FTP).
3. **Install the VPK.** Install `Mushihimesama_1.12.vpk` with VitaShell.
4. **Launch** Mushihimesama from the LiveArea. On the first launch the port converts the game executable into `game.bin`. This takes a few seconds and only happens once.

The final layout on your memory card should be:

```
ux0:data/mushihimesama/
├── app/              (contents of mushihime1AC.app, copied by you)
├── game.bin          (created on the first launch)
├── Documents/        (save data, created automatically)
├── music/            (optional: your MP3s for Stage Music)
├── options.txt       (created automatically)
├── records.dat       (highscores, created automatically)
├── music_cache.dat   (created automatically if you use Stage Music)
└── log.txt           (created automatically)
```

If something goes wrong, the error is shown on screen and saved in `ux0:data/mushihimesama/log.txt`.

## Updating from an earlier version

<img width="960" height="544" alt="shot_002" src="https://github.com/user-attachments/assets/b9db8d41-76e4-4b94-ae46-305dac81f5f5" />

Install `Mushihimesama_1.12.vpk` over your current version with VitaShell. Do not uninstall the old one first: your save, game files, settings and highscores are kept. From 1.0, `controls.txt` is converted to `options.txt` automatically on the first launch.

From 1.12, highscores count only the first credit. On the first launch of 1.12, the highscores made with continues in earlier versions are removed (only once); the rest are kept. To keep them anyway, copy `records.dat` before updating.

The highscores of 1.0 are not lost (they stay in your save and come back if you reinstall 1.0), but they are not shown from 1.01 on: the original game did not record the difficulty or ship type of each score, so the new tables start empty.

## Stage Music (Optional)

<img width="960" height="544" alt="shot_000" src="https://github.com/user-attachments/assets/1d1e7f3a-01cd-46a7-98f8-75c9798ad7ea" />

The PC version can replace the game's music with two arranged soundtracks. This port can do the same, track by track, with your own MP3s of these albums:

- **Matsuri:** *Mushihimesama Cave Festival ver1.5 -Arrange Album-* (CVAS-009). [VGMdb](https://vgmdb.net/album/57888)
- **Arrange:** *Mushihimesama Special Arrange Album* (CVAS-010). [VGMdb](https://vgmdb.net/album/33352)

The recommended source is the **MP3 version of the soundtrack DLC** of Mushihimesama on Steam. The port recognises each file by its audio and plays it with loop points measured for that exact file, so the MP3s must not be changed:

- **OK:** renaming the files or folders, editing their tags or cover art.
- **Not recognised:** files converted from FLAC or another format, re-encoded, trimmed or normalised.

**Setup**

1. Create the folder `ux0:data/mushihimesama/music/` and copy the MP3s anywhere inside it. The easiest way is to copy both album folders as they are; file and folder names do not matter.
2. Launch the game. On the first launch with new files, the port checks them in the background for about two minutes (you can play meanwhile). The result is saved in `music_cache.dat`, so it only happens once.
3. Open the Options Menu (**SELECT**) → **STAGE MUSIC** and choose **Normal**, **Matsuri** or **Arrange** for each track, or for all of them at once with **ALL MUSIC** (it shows *Mixed* when the tracks differ). Changes apply from the next track.

| Row | Plays during |
|---|---|
| Select | Menus |
| Stage 1–5 | Each stage |
| Boss | Bosses of stages 1–4 and the first form of the True Last Boss |
| Last Boss | Stage 5 boss |
| True Last Boss | Last form of the True Last Boss |
| Stage Clear | Stage results |
| Ending | Epilogue and credits |

- The Game Over / Continue music always stays original.
- The port uses 11 tracks of each album: Select, Stage 1–5, Boss, Last Boss, True Last Boss, Stage Clear and Ending. The other tracks (Name Entry, Game Over, 360 Menu) are not used, so you don't need to copy them.
- A row whose MP3 is missing shows *(File not found)*, and the game's own music plays there.

## Bluetooth controllers

The Vita needs a plugin to use a Bluetooth controller. The port reads controllers that a plugin adds as an extra controller, such as ds34vita (DualShock 3 / DualShock 4 / DualSense), VitaControl or X1Vita (Xbox One), and never turns them in TATE. It also reads plugins that merge the controller into the Vita's own buttons; in TATE, press **SELECT + △** if its directions come out turned.

Xbox Series controllers use Bluetooth Low Energy, which the Vita does not support.

## Custom bezels (optional)

The bezels are included in the VPK. To use your own artwork, place a PNG with the same name in `ux0:data/mushihimesama/`; it takes priority over the built-in one.

- `bezel1.png` … `bezel7.png`: YOKO gameplay wallpapers. 960×544; the game covers x 276–683, leaving 276 px of artwork on each side.
- `bezel_menu.png`: YOKO menus. 960×544, with 299 px of artwork on each side.
- `bezel_vertical.png`: TATE. 544×960 (portrait). Only the top and bottom 72 px are shown.

## How the port works

<p align="center">
  <a href="https://www.youtube.com/watch?v=Kl7_U-iWAEY">
    <img width="640" alt="Watch Gameplay Video on YouTube" src="https://github.com/user-attachments/assets/778c7d1b-1a0e-4b13-8733-16afd05abbb2" />
  </a>
  <br>
  <em>Click the image above to watch 60 FPS gameplay on YouTube</em>
</p>

Mushihimesama for iOS is an ARMv7 program written in Objective-C, using OpenGL ES 1.1, OpenAL, AudioUnit and UIKit. The Vita has the same CPU architecture (32-bit ARMv7), so the original machine code runs natively. The port rebuilds the environment around it.

- **Loader.**
  - On the first launch, the port extracts the ARMv7 part of the iOS executable and converts it into a simple image (`game.bin`), with its relocations and the list of system functions it imports.
  - The loader maps the image into executable memory through kubridge, applies the relocations and connects every import to a Vita implementation.
- **Objective-C runtime.** A small, thread-safe Objective-C runtime reads the game's own classes, methods and selectors and handles message sending, retain/release and autorelease pools.
- **iOS frameworks.** The parts of Foundation, UIKit, CoreGraphics, QuartzCore, AudioToolbox and StoreKit that the game uses are reimplemented in C.
- **Graphics.**
  - The game's OpenGL ES 1.1 calls go through **vitaGL**.
  - The game draws its 320×480 screen at native resolution into an offscreen buffer. The port scales it once to the Vita screen: zoomed in YOKO, rotated in TATE.
  - The bezels, the pointer and the Options Menu are composed around and over it.
- **Physical controls.** The game was made for touch only. The port feeds the buttons into the game's own input functions, as the arcade A / B / C buttons, and moves Reco with the arcade speed of the current ship. This includes focused fire with the laser and the arcade acceleration.
- **Audio.**
  - The music streams through a reimplemented AudioUnit.
  - Sound effects go through OpenAL.
  - Both are mixed at 48 kHz in software on their own CPU core, costing well under 1 ms per frame.
  - **Stage Music:** the game's own music player keeps running (with its volume, fades and pause), but its samples are replaced by your MP3. The MP3 is decoded by the Vita's hardware audio decoder, after the port checks on your console that its output matches a software decoder (dr_mp3) sample for sample, also at the loop point; files that do not match are decoded in software. Loops jump at sample-exact points with a 23 ms crossfade.
- **Save data.** Saves are written atomically, with a backup copy, to `ux0:data/mushihimesama/Documents/`.

## Known limitations

- Online features (rankings and news) do not work: their servers no longer exist. The buttons that advertise other CAVE games do nothing useful; you can ignore them.
- The slowdowns of the original game are kept, exactly as on iOS.
- The Double Tap option for the Open / Close icon needs quick taps.
- Taking a screenshot pauses the game for a second or two while the PNG is saved.
- With Stage Music, a replaced track starts about 0.05–0.1 seconds after the original one would, the time needed to open the MP3 on the memory card.
- Untested on PlayStation TV.

## Credits

- **Mushihimesama / Bug Princess** © 2011 CAVE CO., LTD. All rights reserved. This is an unofficial, non-commercial fan project, not affiliated with or endorsed by CAVE.
- **LiveArea manual:** written for this port with information from [shmups.wiki](https://shmups.wiki/library/Mushihimesama) and the [Steam community guide](https://steamcommunity.com/sharedfiles/filedetails/?id=3210851427).
- **VitaSDK** and the Vita homebrew community.
- **vitaGL** by Rinnegatamante.
- **kubridge 0.3.1 Hotfix** by bythos14.
- **stb_image, stb_truetype and stb_image_write** by Sean Barrett (public domain / MIT).
- **dr_mp3** by David Reid, based on minimp3 by lieff (public domain / MIT-0).
- The arranged soundtracks are not included; they belong to CAVE and their composers and arrangers.
- **Fonts:** Liberation Sans Bold (SIL Open Font License) and IPAGothic (IPA Font License); license files are included in the VPK.
- **touchHLE**, used as a reference to compare the port's behaviour with the original game.
- Port by nahucirujano.
