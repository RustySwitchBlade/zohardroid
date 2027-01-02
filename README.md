<p align="center"><img src="docs/images/zohardroid-logo.png" alt="Zohardroid" width="160"></p>

<h1 align="center">Zohardroid</h1>

<p align="center">
<a href="https://github.com/RustySwitchBlade/zohardroid/releases/latest"><img src="https://img.shields.io/github/v/release/RustySwitchBlade/zohardroid?label=Download&color=2ea44f" alt="Download the newest version"></a>
<a href="https://github.com/RustySwitchBlade/zohardroid/releases"><img src="https://img.shields.io/github/downloads/RustySwitchBlade/zohardroid/total?label=downloads" alt="Downloads"></a>
<a href="#what-you-need"><img src="https://img.shields.io/badge/Android-10%2B-3DDC84?logo=android&logoColor=white" alt="Android 10 or newer"></a>
<a href="https://github.com/RustySwitchBlade/zohardroid/issues"><img src="https://img.shields.io/github/issues/RustySwitchBlade/zohardroid?label=open%20issues" alt="Open issues"></a>
<a href="LICENSE"><img src="https://img.shields.io/badge/license-MIT-blue" alt="MIT License"></a>
<a href="https://discord.gg/8ESDZZeAG8"><img src="https://img.shields.io/badge/Discord-join%20us-5865F2?logo=discord&logoColor=white" alt="Discord"></a>
</p>

> **To play, [download the newest version](https://github.com/RustySwitchBlade/zohardroid/releases/latest)** and follow [Installing](#installing). You need a disc image made from your own disc. **No game data is included**, here or in any download.

An unofficial Android fork of [Project Zohar](https://github.com/OpokXeno/project-zohar), the unofficial, fan-made PC port of the ***Xenosaga* trilogy** for the PlayStation 2.

**This is a very early release, and it's still being worked on.** Expect crashes, missing parts and slow spots. What has been tried and what has not is [written down openly](#tried-and-not-tried-yet).

> **I'm not affiliated with the Project Zohar decompilation team in any way.** They made the PC port, and I'm just making an Android port of it. They don't make, check or support this version, so please don't send Android problems to them. [Report them here](https://github.com/RustySwitchBlade/zohardroid/issues) instead.

## State

| Game | On Android | |
|---|---|---|
| **Episode&nbsp;I** | **Playable** | Converting the disc, loading a save, walking around, battles, movies. Nobody has reported playing the whole story yet |
| Episode&nbsp;II | Not tried | Included from the original, never started on Android |
| Episode&nbsp;III | Not tried | Included from the original, never started on Android |

### Phones

| Phone | Episode&nbsp;I |
|---|---|
| **Pixel 8 Pro** | Playable. This is the phone I test on most |
| **Samsung Galaxy Note 20 5G** | Runs for a player with a custom graphics driver (Turnip), at 44 to 57 pictures a second in android15, depending on the settings. The [crash at the start](https://github.com/RustySwitchBlade/zohardroid/issues/2) in 0.4.3-android10 is fixed since android11 |
| **Samsung Galaxy Note 20 Ultra 5G** | Playable for a player, at 40 to 60 pictures a second with an earlier version. Now and then [a few seconds of lag](https://github.com/RustySwitchBlade/zohardroid/issues/6) around the drill mini-game in android15 |
| **Umidigi A3S**, 2 GB of memory | Most places I tried run at the game's own 30 pictures a second, and at 55 to 60 with *Frame rate* set to 60. Cutscenes with many effects are slower |

Have you tried another phone or a handheld? [Tell me how it runs](https://github.com/RustySwitchBlade/zohardroid/issues).

### Tried, and not tried yet

| | |
|---|---|
| **On a phone** | Converting a whole real disc, also from a packed file. The title screen, loading a save, walking in the first scene, movies with sound, and half an hour of battles and changing places without a break |
| **By a player** | The converted game on an SD card, a PS4 controller, and unlocking RetroAchievements |
| **Known not to work well** | On the Umidigi A3S, ambient occlusion and glow stop the game, so leave them off there. In a very long session, Android could close the app because its memory grows |
| **Not tried yet** | The whole story of Episode I, Episodes II and III, handhelds, and game data on a USB drive |

## What this fork adds

| | |
|---|---|
| **Touch controls** | Buttons that you can move, resize, make see-through or hide, and that fade out when you don't use them. Sticks that come to your finger, if you like. Menus made for tapping |
| **Converting on the phone** | Your disc is converted right on the phone, without a computer. Packed discs (`.7z`, `.zip`) work too |
| **Steady 60 fps** | Off by default. Runs the game at 60 fps and, when your phone can't keep up, lowers the resolution and then turns effects off until there is room again |
| **Faster drawing** | Makes slow phones much faster. You can turn it off under **Settings > Graphics** |
| **Sharp letters** | Episode I's dialogue, subtitles and menus with high-resolution letters, from 720p on. You can turn them off under **Settings > Graphics** |
| **Moving your saves** | Back up all saves to one `.zip`, and import them on another phone |
| **Report a problem** | Fills in a bug report with your phone's details and lets you read it before anything is sent |

Achievements and the version check need the internet. Some phones let you decide that for each app: if nothing arrives, allow **Network** in the app's permissions. Everything else works without it.

## What you need

- An arm64 phone or handheld with Android 10 or newer and Vulkan 1.1
- About 9 GB of free space for Episode I, in the phone or on an SD card (exFAT), and room for your disc image until it's converted. It should also work from a USB drive that you plug into the phone, but nobody has tried that yet.
- A disc image (`.iso`, `.chd`, `.cso` or `.zso`) that you made from your own disc: the North American or Japanese release. European (PAL) discs, *Episode I Reloaded* and Japanese budget reissues don't work. It can also be a `.7z` or `.zip` with the `.iso` in it: the app unpacks it while it converts, without a second copy of it on the phone. Anything else, such as a `.rar`, has to be unpacked first.

## Installing

1. Download the `.apk` from [Releases](https://github.com/RustySwitchBlade/zohardroid/releases) and install it. Android asks you to allow apps from outside the Play Store. Up to version 0.4.2-android6, the app is still called Project Zohar on the phone.
2. Copy your disc image to the phone, for example into the folder `Download`.
3. Open the app, press **Play**, then **Select file**, and choose your disc image.
4. Press **Convert**. This can take 15 minutes or more, so keep the app open and plug the phone in if you can. If it gets interrupted, the next conversion continues where it stopped. You can delete the disc image afterwards.
5. Press **Play**. The first start takes a minute or more while it compiles the shaders. Later starts are much faster. Phones with a PowerVR Rogue chip compile the shaders while you play instead, so the first seconds can stutter there.

Did you already convert the disc with [Project Zohar](https://github.com/OpokXeno/project-zohar) on a computer? Then you can [copy the result to the phone](android/README.md#game-data) instead.

To update, install the new `.apk` over the old one. Your game data, saves and settings stay. The first start after an update can take a minute or more again. **Uninstalling the app deletes them.**

## What's new

**0.5.0-android16**

- **Fixed: the game could freeze when a movie started.** If you had left the game for a while, the sound sometimes didn't come back, and the next movie then waited for it forever. Now the sound restarts by itself, and movies never wait for it.
- **Faster on slow phones.** On my Umidigi A3S with *Frame rate* set to 60, walking around and battles now average about 55 to 57 pictures a second. In the cutscene I measured, the slowest part went from 17 to about 30.
- **Fewer stutters around battles on slow phones.** What a battle and the place after it need now stays in memory, and the shaders your phone has needed before are ready early. In the battle I measured on my Umidigi, there were 2 to 6 stutters at the start instead of 5 to 8 (only a few tries), and the one at the end is gone.
- **More choices for the touch controls.** Under *Settings > Controls > Move, resize and hide the buttons* you can now hide any control except the symbol that opens the settings, make it as small as 30 % and set how clear it is, down to invisible. With *Floating sticks* on, the stick comes to wherever your finger lands.
- **Larger achievement messages.** They were tiny on a phone. *Settings > Achievements > Notification size* goes from 50 to 300 %.
- **Steady 60 fps does more.** When lowering the resolution isn't enough, it now also turns effects off, ambient occlusion first, and brings them back one at a time when your phone has room again. It works at 480p and lower too.
- **Less work for the processor with ambient occlusion on,** when *Model vertices* is set to *precise*, and *Lighting* and *Shadows* to the original.
- **The FPS display tells you more.** The GPU number used to leave out part of the work. The display now also says when battery saver is on or your phone is hot, because both slow the game down.
- **Fixed: short hangs on phones that send key presses by themselves.** My Umidigi does that, most likely when I touch its fingerprint sensor. Each time, the game stopped for about half a second.
- **Achievements:** the app can now read how much damage an attack did, which it couldn't before. If there are achievements it can't check, it tells you how many when the game starts.
- **Pied Piper:** the app now mentions that JoiPlay can run the download on your phone.
- **If you report a problem,** the log now says what most likely caused the longer stutters.
- **Everything from [Project Zohar 0.5.0](https://github.com/OpokXeno/project-zohar/releases/tag/0.5.0)**, except two things: its Flash player for *A Missing Year*, and softer edges around blurred backgrounds at higher resolutions, which stay off while *Faster drawing* is on. One fix you may notice: opening the menu or an automatic save holds up the game much less at a high resolution.

Older versions:

<details>
<summary>0.4.3-android15</summary>

- Faster on slow phones. On my Umidigi A3S with *Frame rate* set to 60, the walking parts of Episode I that I tried now run at 50 to 60 pictures a second, and the first battle at about 50. With android13 they had 30 to 46. Cutscenes with many effects are still slower, 30 to 40 in the one I measured. **Settings > Graphics > Faster drawing** turns this off as well.
- Sharp letters for Episode I's dialogue, subtitles and menus when *Internal resolution* is 720p or higher. The app draws them on your phone. Numbers, headings and the names of attacks in battle still look as before. You can turn it off: **Settings > Graphics > Sharp letters**.

</details>

<details>
<summary>0.4.3-android14</summary>

- Leaving the app right after you start it, or while the shaders compile, no longer crashes the game or the app's menu.
- The touch controls fade out when you haven't touched the screen for a while (10 seconds, or what you choose in **Settings > Controls > Hide when not used**), and right away when you use a controller. A touch brings them back. Tested with imitated controller input only, not with a real controller yet.
- Much shorter starts on phones with a PowerVR Rogue chip: 2 to 4 seconds on an Umidigi A3S instead of 26 at every start.
- On such a phone with the same chip and driver as the Umidigi A3S, *Lighting* and *Shadows* no longer close the game: what the driver can't do stays off.
- The CPU figure on the screen counts the whole processor, not one core.

</details>

<details>
<summary>0.4.3-android13</summary>

- The slowest places I had found on the Umidigi A3S now run at about 30 pictures a second, too. They had 17 to 25 with android12, and 4 to 10 before that where I measured it. They are the places of Episode I where the distance is blurred. The picture looks the same: no color is more than one step of 255 off. **Settings > Graphics > Faster drawing** turns this off as well.

</details>

<details>
<summary>0.4.3-android12</summary>

- Much faster on slow phones. On an Umidigi A3S (2 GB of memory), most scenes and battles of Episode I that I tried now run at about 30 pictures a second, the game's own speed. The ones I measured before this version had 8 to 14. The heaviest places I found are still below that: 16 to 23, up from 4 to 10. The picture is the same but for a few pixels. If something looks wrong or the game crashes, you can turn it off: **Settings > Graphics > Faster drawing**.
- The converted game can go on an SD card: **Game data > Change location**. The card has to be formatted as exFAT. Your saves always stay in the phone's own storage. Tried on an emulator with a virtual card, not with a real one yet.
- Converting is quicker on slow phones: the part that prepares the graphics takes about 30 % less time on the Umidigi A3S.

</details>

<details>
<summary>0.4.3-android11</summary>

- The game's memory grows more slowly. On the Pixel 8 Pro it grew from 1.1 to 2.5 GB in half an hour before, and now from 1.0 to 1.6 GB in a quarter of an hour. In a very long session Android could still close the app.
- Your saves can move to another phone: **Settings > Saves > Import and export saves > Back up all saves** makes one `.zip`, and *Import saves* takes it back. Memory card images and `.psu` and `.max` files can be imported too.
- On Snapdragon phones you can choose another graphics driver, such as Turnip, in the Graphics settings.
- The launcher needs about half the memory it did (measured on an Umidigi A3S).
- The game saves when you leave the app, because Android often closes apps in the background. It uses the AUTOSAVE slot, in Episode I only for now, and only while *Autosave* is on and you walk around. If there is an autosave already and you load an older save or begin a new game, leaving the app doesn't replace it and saves nothing. The next regular autosave does replace it, within about 10 minutes of play unless you changed that.
- A message tells you when an autosave fails, for example because the storage is full.
- Time outside the app no longer counts as play time in Episode I.
- Touch buttons work when Android reports a part of your phone as a gamepad, and the first press of L2 and R2 no longer gets lost.
- If your phone's graphics driver crashes on a lighting or shadow effect, the app leaves that effect off after that (on Android 10 after a second crash) and tells you. The driver version from the crash report of a Galaxy Note 20 5G is recognized from the first start.
- After two crashes in a row while starting (four on Android 10), the game tries safe graphics settings, and keeps them only if they work.
- On an Umidigi A3S, the only phone with a PowerVR chip that was tried, the app and the game now start every time. Before, only the first start worked. It takes about half a minute to the title screen, and smoke and dust have hard edges where they meet the scene, as on the PlayStation 2. Leave ambient occlusion and glow off there: they stop the game.

</details>

<details>
<summary>0.4.3-android10</summary>

- Everything from [Project Zohar 0.4.3](https://github.com/OpokXeno/project-zohar/releases/tag/0.4.3), the newest version of the original.
- Cutscenes can have a shape of their own: **Settings > Display > Cutscene aspect ratio**. For example, play in 16:9 and see the cutscenes in 4:3, as on the PlayStation 2. This is for the scenes the game draws itself, not for movies.
- Fewer short stops during play, because more of the graphics is prepared when a game starts.
- Bunnie's glass of carrot juice in Episode I no longer stays floating outside his house.
- Episode II has several fixes, and in Episodes II and III weapons and mechs cast dynamic shadows too. Nobody has tried these two episodes on Android yet.

</details>

<details>
<summary>0.4.2-android9</summary>

- A disc image inside a `.7z` or `.zip` works as it is. Choose that file, and the app unpacks it while it converts. On a Pixel 8 Pro, a whole disc took about 15 minutes that way.
- Damaged and incomplete discs are caught, and the messages say what's wrong with a disc image that can't be used.

</details>

<details>
<summary>0.4.2-android8</summary>

- Movies play, with their sound. Tested on a Pixel 8 Pro.
- The app converts your disc itself. Tested on a Pixel 8 Pro with a whole real disc.
- L3 and R3 are on the screen. **Settings > Controls > Move and resize the buttons** changes where all the buttons are.
- Achievements, through a free [RetroAchievements](https://retroachievements.org) account and in casual mode only. Signing in hasn't been tried on Android yet, so reports about that are welcome too.
- When the app opens, it asks GitHub whether a newer version is out. It never downloads or installs anything by itself, and you can turn this off under **Settings > Advanced**.

</details>

## Found a problem?

Choose **Report a problem** in the app's menu, or press and hold the app's icon if it doesn't start. You can read the whole report first. The app then opens a filled-in issue on GitHub in your browser, where you sign in (a free account is enough) and send it. You can also [open an issue](https://github.com/RustySwitchBlade/zohardroid/issues) yourself. Everyone can read what you post there, so please don't attach game files.

For questions, or to tell others how it runs on your phone, join the [Zohardroid Discord](https://discord.gg/8ESDZZeAG8).

## What is here

| | |
|---|---|
| [android/README.md](android/README.md) | How to build the app, how it fits Android, and what has been measured. Start here if you want to build it yourself |
| [`android/`](android) | The Android app around the game |
| [`app/`](app) | The launcher and its settings |
| [`base/`](base) | What all three games share, such as drawing, sound, input and saves |
| [`games/`](games) | The code of each episode |
| [docs/README.md](docs/README.md) | The guides of the original project. They describe the PC version |
| [CONTRIBUTING.md](CONTRIBUTING.md) | The original project's guide for contributors |

## Credits and license

Zohardroid is a fork of [Project Zohar](https://github.com/OpokXeno/project-zohar) 0.5.0. The decompilation and the PC port are the work of the Project Zohar contributors, who had no part in the Android version. Only the Android changes were made here. If you want to play on a computer, get the original.

Both are under the MIT License, see [LICENSE](LICENSE). Third-party components keep their own licenses, listed in [licenses/README.md](licenses/README.md).

Like the original, this project is developed with AI assistance.

This repository was called `project-zohar-android` until December 25, 2026.
