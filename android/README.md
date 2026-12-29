# Building Zohardroid, and how it works

Zohardroid is an unofficial Android (arm64) version of [Project Zohar](https://github.com/OpokXeno/project-zohar): the same launcher and game sessions, drawn through Vulkan by the same graphics library. What it is and how to install it: [README.md](../README.md). This folder holds the Gradle project of the package and the script that builds it. **No game data is in the package**: you convert your own disc, as on the other systems.

Status: a very early release that is being worked on. See [What works and what does not](#what-works-and-what-does-not).

## How the program fits Android

| On the other systems | On Android |
| --- | --- |
| A program `zohar` | The library `libmain.so`, which the activity `ZoharActivity` loads. SDL's Java part (from the pinned SDL source) calls its `main` |
| The launcher starts the program again as a process for each game session | The launcher's activity starts `ZoharGameActivity`, which the manifest puts in a process of its own (`zp_spawn_self_start` in `base/infra/platform/zp.cpp`) |
| The program's own files beside it (`lang/`, `ui/`, `x1.project.zpk`) | Assets of the package below `zohar/`, written to the application's private storage at the first start and after every update (`android_unpack_program_files`) |
| The user's folders below the system's per-user folder | `Android/data/io.github.projectzohar.android/files/` on the shared storage: `data/`, `config/`, `cache/`, `mods/`. A computer reaches it over USB. Uninstalling the application removes it |
| A window handle for the graphics surface | The system's `ANativeWindow` (`ZP_NATIVE_ANDROID`) |
| A window that keeps its surface | The system takes the surface away while the application is not in front. The session and the launcher let go of it and take the new one (`zp_set_surface_callback`, `zr_context_set_window`), and the game pauses in between; while the shaders compile at the start, that goes on meanwhile (`zp_follow_surface`). The system waits up to 4 seconds for the program while it makes the graphics device or sets up the surface (`ZoharSurface`, `zp_surface_hold`). On a phone sold with 3 GB of memory or less the launcher lets go of its whole graphics device meanwhile and makes a new one when it is back (`surface_changed` in `app/launcher/launcher.cpp`) |
| The log on the terminal | The system log under the tag `zohar` (`adb logcat -s zohar SDL`), and `data/logs/` as elsewhere |

## Building

Requirements: CMake 3.25+, Ninja, a JDK 17, Git, and the Android SDK with NDK 27.2.12479018, a platform (android-36) and build tools 35.0.0.

First the movie decoding library, once (FFmpeg with dav1d inside it, a few minutes). Without it the app works and skips the movies. It needs Meson, `make` and `pkg-config` too, and Linux: its folder below `third_party/_cache` can be copied to a computer with Windows.

```sh
android/build_ffmpeg.sh
```

Then the package. On Linux:

```sh
android/build.sh --program-dir /path/to/zohar-for-the-computer
```

On Windows:

```powershell
powershell -ExecutionPolicy Bypass -File android\build.ps1 -ProgramDir C:\path\to\zohar-for-windows
```

`build.sh` (`build.ps1`) builds the native libraries in `build/android-arm64` (CMake with the NDK's toolchain file), puts them and the program's files into the Gradle project, and builds `android/app/build/outputs/apk/debug/app-debug.apk`. `-Install` (`--install` on Linux) then installs it on the connected device.

`-ProgramDir` (`--program-dir`) names the folder of a build or release of the program for the computer. The project data packs (`x1.project.zpk`, …) are taken from it, because the tool that writes them (`zpack`) is a program of the build machine, which a build for Android does not make.

## Game data

The app converts a disc image itself: **Play** asks for it, and the system's file chooser gives it. That chooser gives the address of a document (`content://…`), not a path. The launcher keeps the address with the document's name after a `#`, holds on to the permission to read it, and opens it through the activity (`zp_open_document`, `ZoharActivity.openDocument`) wherever the disc reader opens a file (`zd::open_image_file`). A document that cannot be read from any place, as some cloud services give, is refused as a file that cannot be read. A `.7z` or `.zip` with the image in it can be chosen as it is: it is unpacked while it is read, without a copy on the device ([images in packed files](../docs/base/disc.md#images-in-packed-files)). The program goes on converting while the screen is on. When it is stopped, or the system ends it, the next conversion goes on from there. The data always go into the app's own folder.

The data can also come from a computer. Convert your disc with the program there (its launcher, or `zconv`). The converted packs are in its data folder, `data/x1/` for Episode I. Open the application on the device once, which makes the folders there, and close it. Then copy the folder `x1` into `data/`:

```powershell
adb push C:\path\to\data\x1 /sdcard/Android/data/io.github.projectzohar.android/files/data/
```

The target ends with `data/`, not with `x1`. When `adb` answers `remote secure_mkdirs failed: Operation not permitted`, the folder `x1` was not there yet: version 0.4.2-android2 and older do not make it. The failed copy has left an empty one behind, so the same command works the second time. `adb shell mkdir /sdcard/Android/data/io.github.projectzohar.android/files/data/x1` makes it by hand.

The converted data can also go on a memory card: **Change location** in the dialog of a game's data offers the application's own folder on each card in the phone (`getExternalFilesDirs`, `storageCards` in `ZoharActivity.java`), which needs no permission: `/storage/<card>/Android/data/io.github.projectzohar.android/files/data/x1`. The setting is `files.data.x1`. Episode I's `main.zpk` has about 7.7 GB, and FAT32 holds no file over 4 GB, so such a card is shown but not offered; its kind is read from the system's table of mounts (`data_folder_mount_is_fat32` in `app/settings/data_folder.cpp`). While the card is out, the dialog says so, and nothing is deleted or made elsewhere. Data that are converted already are not moved. Saves and settings stay in the phone's own storage.

Saves go in and out in the app: **Settings > Saves > Import and export saves**. *Back up all saves* writes one `.zip` with every save, the autosave included, and *Import saves* takes it back on another phone. It also takes a memory card image, a `.psu`, a `.max` or a `.zsav` file, and a `.zip` with any of them. The system's choosers give documents and not paths here too: the app reads and writes them by way of a file in its cache folder (`app/launcher/save_files.cpp`). Without the app's help the saves are in `data/x1/saves` of the same folder, and `adb` copies them either way.

Data that an earlier version converted can need its graphics (`render.zpk`) made again. The launcher says *Conversion not finished* then; Play offers *Prepare the graphics*, which does it on the device from `main.zpk`, without the disc.

## Starting

The application's icon opens the launcher. For tests, arguments of the program (`zohar --help` on the computer lists them) can be given from the computer:

```powershell
adb shell am start -S --activity-clear-task -n io.github.projectzohar.android/.ZoharActivity --es argline "--game x1 --stats-every 10"
adb logcat -s zohar SDL
```

`-S` ends a running instance first: a start with arguments never reaches a program that is already open.

`--set KEY=VALUE` changes a setting for that run only. An application is started without an environment, so `--env ZOHAR_NAME=VALUE`, which only the Android version has, stands in for the switches the renderer reads from it, such as `ZOHAR_VK_CACHE=0` (no pipeline cache at all), `ZOHAR_VK_CACHE_FILE=0` or `1` (no file, or a file on PowerVR too) and `ZOHAR_ZPREPASS=1` (the scene's depth drawn first, as on a computer).

## Compiled shaders

A phone's graphics driver needs over a minute to compile the shaders of a game session. The program keeps the result in `cache/shaders/` of its folder on the shared storage (`game.vkcache` and `menus.vkcache`, a few megabytes), so only the first start takes that long. PowerVR's Rogue chips are the exception: every start compiles there (see below). Another version of the application or of the graphics driver, or graphics settings that were not used before, compile what is missing once more. The files can be deleted at any time.

Before a game starts, the program also has the library build the graphics states that its draws will ask for (`zr_gpu_warm_draw_programs`), so that they are not built in the middle of play. That is needed at every start, also with the shaders kept. With the effects of the measurements below these are 27 programs in 535 states since 0.4.3-android10, which takes a Pixel 8 Pro 4.2 seconds (measured with 0.4.3-android10, whose programs were longer), and 375 states in 2.8 seconds before. In four battles with these effects no state was left to be built in play, against two to five before (counted on a computer that draws the way a phone does).

The graphics library has no function for this. `base/render/gpu/zr_vk_cache.cpp` answers in its place when the library looks up the driver's functions (the linker option `--wrap=dlsym` in `base/CMakeLists.txt`), and gives the driver a pipeline cache where the library names none. A file that is damaged, or with which the program ended early twice in a row, is thrown away.

The same file has the driver give memory back. The library resets its pools of command buffers after each use but never asks for their memory, and the driver keeps the most that each buffer ever took. On a Pixel 8 Pro the graphics memory grew by about 48 MB with each minute of battles and place changes. Now each pool gives its memory back once in 60 resets (about four seconds). `--env ZOHAR_POOL_RELEASE=N` changes the number, 0 turns it off.

## Graphics drivers that crash

A graphics driver can crash while it compiles a program, and that ends the whole application: there is no error to answer to. On a phone where it happens at the start, it would happen at every start. Three things keep that from going on:

- **A note before the risky step** (`base/include/zohar/ztrial.h`). Before the programs of the per-pixel lighting and of the shadow maps are compiled for the first time with a driver, the step is written to `cache/shaders/game.steps`, and marked as passed after it. When the next start finds it still under way, and Android says that the last session crashed (`CrashWatch.lastGameEnd`), it leaves the step out: *Lighting* stays per vertex, *Shadows* original, and the game says so. The same goes for a step on which the driver gave up twice in a row without crashing, since that can cost the program the whole device (the Umidigi A3S below). A session that the player or the system closed does not count. Where nobody can say how it ended, as on Android 10, two such ends count as one crash. After an update of the driver the step is tried again.
- **Drivers that are known to crash** are not tried (`zr_gpu_lighting_known_bad` in `base/render/gpu/zr_gpu.cpp`): the Adreno 650 with Qualcomm's compiler EV031.32.02, from [issue 2](https://github.com/RustySwitchBlade/zohardroid/issues/2), and the PowerVR GE8300 with the driver 1.11, which gives up on the lighting after six seconds and closes the game with it.
- **After two crashes in a row while starting**, up to ten seconds into the game, the next start takes the defaults of the Graphics settings, except the Advanced ones, and no HDR (`app/settings/start_guard.h`). When that did not help, or they were in force already, it computes the models on the processor too (*Model vertices*: precise). The settings file gets them after ten seconds of play or an orderly end. When nothing helps, the player's own settings come back.

More faults of PowerVR's drivers are known and gone round. On every PowerVR chip two kinds of states are made without the saved shaders, because they crash with them: those without a fragment program, which draw depth alone, and those with an unused color slot, as the reflections have (`crashes_from_cache` in `base/render/gpu/zr_vk_cache.cpp`). The Rogue chips need more. Their driver takes back what it compiled, and the programs then draw noise, crash or never end, so nothing is saved there and every start compiles (`no_file`, `ZOHAR_VK_CACHE_FILE`). It waits only for the few programs that the game needs at once, and the others follow in the background while it runs (`ZOHAR_STATE_STORE`, [The render device](../docs/base/render-device.md)): on the Umidigi A3S 3 to 4 seconds instead of 26. A program that drops pixels inside the functions it calls never ends, so the pixels are dropped once at its end (`zr_wgsl_drop.h`, `ZOHAR_DROP_AT_END`). The compiler crashes on the program for soft smoke edges, so smoke and dust have the original's hard edges (`ZOHAR_SOFT_PARTICLES`). The models are always computed on the processor there, because the graphics chip gives other results (`ZOHAR_VERTEX_STAGE_TRY=1` tries it all the same). Not gone round: ambient occlusion stops the game on an Umidigi A3S, with glow too. Both are off by default.

The log names the driver (`driver:`). For tests: `--env ZOHAR_GPU_TRIAL_CRASH=lighting` (or `shadows`) crashes in place of that step, `--env ZOHAR_GPU_DRIVER=NAME/WORDS` stands in for the driver's name and words, and `--env ZOHAR_GPU_TRIALS=0` tries both steps and keeps no notes of them. The crashes while starting are counted all the same, except in a start with `--set`.

## Another graphics driver

On phones with an Adreno chip the launcher's Graphics settings begin with *Graphics driver*. It takes a driver package as other Android programs do ([ADPKG](https://github.com/bylaws/libadrenotools/blob/master/tools/ADPKG.md), `.adpkg.zip`), for example of Turnip, the open driver of the Mesa project. **Nobody has tried this on such a phone yet.** On a Pixel 8 Pro (Android 17), whose chip is a Mali, the loading was tried with a copy of the phone's own driver, with which the game ran as usual, and with Turnip T31v2, which found no chip it knows, so that the game went on with the phone's own.

- **The package** is checked before anything of it is written (`app/settings/driver_package.cpp`): its description, the names in it, and that its libraries are for arm64. The driver then lies in the application's private folder, since Android runs no library from the shared storage. No driver comes with the application.
- **Loading.** The graphics library finds Vulkan through `base/render/gpu/zr_vk_cache.cpp`. With a driver chosen, `zr_vk_driver.cpp` hands it a second copy of the system's Vulkan library that loads the player's driver in place of the phone's, by way of [libadrenotools](https://github.com/bylaws/libadrenotools). That library works on the system's linker, so it stands in a file of its own, `libzohar-driver.so`, which is not opened on any other phone or without a driver.
- **The way back.** The launcher always runs on the phone's own driver. A game that crashes in its first ten seconds with the other one, that finds no graphics chip with it, or for which the system will not load it, goes on with the phone's own and says so (`app/settings/gpu_driver.h`). So does one that twice in a row did not get past making the graphics device, because it hangs there. A driver that has worked before may crash once. Android 10 does not say how a program ended, so there it takes twice as many crashes.

The log says `the player's graphics driver:` and, as always, `driver:` with the name the driver in use gives itself. `--env ZOHAR_DRIVER_ANY=1` offers the setting on every chip, for tests.

## Steady 60 fps

*Steady 60 fps*, first in the Graphics settings and off by default, runs the game at 60 pictures a second. The effects the player chose stay on; only bounce light and reflections stay off, SMAA takes the place of supersampling, and the resolution stays at 1080p or below. The resolution follows what the graphics chip can do: in steps of 1080, 990, 900, 810, 720 and 600 lines it goes down when the pictures are late or nearly so, straight to a step that also fits the heaviest moment of the last two minutes, and comes back when that has passed or the phone has cooled. With 1080p or more chosen it starts at 900, since the big attacks of a battle need that, and at 720 on a phone that is hot already (`display_steady_turn` in `app/settings/display.cpp`). At the console's own resolution, which is the default, and at 480p it stays as it is, and so it does on a phone whose graphics driver reports no times. It decides once a second from the figures of the statistics, so a run with `--stats-every 5` lets it react five times as slowly as in play: measure with `--stats-every 1`. The models take the *very fast* vertex stage where *fast* is chosen. The player's own choices are kept and return when it is turned off.

With or without it, the program draws in ways made for phones, which look the same or nearly so (`zr_phone_way` in `base/include/zohar/zr_phone.h`). For measuring, `--env ZOHAR_PHONE_WAYS=0` turns all of them off, on a computer `ZOHAR_PHONE_WAYS=1` turns them on, and each has a switch of its own (`--env NAME=0` or `1`): `ZOHAR_MULTI_DRAW`, `ZOHAR_RUN_STEPS`, `ZOHAR_PLAIN_DRAWS`, `ZOHAR_SHADOW_WINDOW` (512, 1024, 2048 or 4096 texels, 0 for none), `ZOHAR_SHADOW_TRIM`, `ZOHAR_SHADOW_ORDER`, `ZOHAR_SHADOW_SCISSOR`, `ZOHAR_SHADOW_REACH`, `ZOHAR_SHADOW_DEPTH16`, `ZOHAR_CONTACT_SKIP`, `ZOHAR_OCC_LIGHT`, `ZOHAR_JOIN_PASSES`, `ZOHAR_COMPOSITE_DRAWS`, `ZOHAR_TONE_SHORTCUT`, `ZOHAR_NO_SCENE_DITHER`, `ZOHAR_DOF_DIV` (2 to 4), `ZOHAR_PLAIN_PRESENT` (a short program that shows the picture), `ZOHAR_LEAN_DRAWS` (the movie filters in a program of their own), `ZOHAR_SHADOW_MARKS` (volume shadows without copies of the picture), `ZOHAR_SOFT_LAYERS`, `ZOHAR_SOFT_PAIRS`, `ZOHAR_SOFT_RUN` and `ZOHAR_RUN_EDGES` (soft focus without copies of the picture, in one pass), `ZOHAR_SPARE_COPIES` (no copy of the picture for a next one that does not ask), `ZOHAR_COPY_DRAWS`, `ZOHAR_SMALL_TARGET` (8 bits a color at the original resolution), `ZOHAR_SHORT_FOG` (short programs with fog, for surfaces without a texture and for draws without color), `ZOHAR_STRIP_ROWS`, `ZOHAR_VERTEX_FOURS`, `ZOHAR_ROW_JOBS`, `ZOHAR_ROW_LONE` and `ZOHAR_DROP_OUTSIDE` (the vertex stage on the processor), `ZOHAR_PLAIN_STREAMS` (vertices sent without a comparison), `ZOHAR_KEEP_FRAMEBUFFERS` (PowerVR), `ZOHAR_EARLY_SUBMIT` and `ZOHAR_FRAME_LATENCY` (1 to 4 pictures, 0 for the library's own). The size of the memory blocks is `ZOHAR_MEMORY_BLOCKS` (0 large, 1 growing, 2 small), and `ZOHAR_LOW_MEMORY=1` treats a phone as one with little memory. The hints to Android's scheduler (`base/infra/platform/zp_perf_hint.h`) are apart from these: `ZOHAR_PERF_HINT=0`.

One of them leaves something out: the soft edges at the depth of a soft focus, which the original project draws at raised resolutions (`ZOHAR_NO_DEPTH_FEATHER`). Each change to a pass that reads the depth makes a phone store the picture and load it again. `--env ZOHAR_NO_DEPTH_FEATHER=0` draws them, as *Faster drawing* off does.

Measured on a Pixel 8 Pro in Episode I on December 25, 2026, at 43 °C and charging, with this setting, 1080p chosen, dynamic shadows of high quality, ambient occlusion, SMAA 4x, depth of field, lens flares, AgX and dithering, a figure for each second (`--stats-every 1`):

| Run | Seconds | Mean | Slowest second |
|---|---|---|---|
| Battle 2.1 | 75 | 59.9 | 59 |
| Battle 16.1 | 83 | 59.9 | 59 |
| Battle 50.1 | 83 | 59.9 | 58 |
| The scene `cf0210` | 36 | 59.9 | 59 |

Being hot, the phone started at 720 lines and stayed there. The opening seconds of a run, in which it still loads, are not counted. Started at 900 lines instead, each battle had two to four seconds below 58, the slowest 48. The battles play themselves: `--game-arg battle=2.1,switches=1.1.0,pilot=1,kit=1,level=45`. Battle 1.1 is the tutorial, which waits at a message and says little about speed. Episodes II and III have not been measured.

## Reporting a problem

**Report a problem**, in the launcher's menu and in the settings over a game, opens a screen of its own (`ReportActivity.java`). A long press on the application's icon offers it too, for when the program does not start. The player writes what happened, chooses what goes along and can see all of it, and then:

- **Open on GitHub** opens the project's page for a new issue in the browser with the report filled in. The player signs in there, can change the text, and sends it. An address holds about 6,000 characters, so the log is shortened, and the whole text is copied to the clipboard as well.
- **Save the full report to Downloads** writes a zip file with the complete logs, to attach to the issue.
- **See or comment on earlier reports** opens the list of issues.

The application sends no report itself, and holds no key for GitHub.

What a report can hold:

| Part | From | What is in it |
| --- | --- | --- |
| The phone | `DeviceInfo.java` | Model, Android version, chip, graphics, memory, storage, screen, heat and battery. No serial number, identifier, account, network or place |
| The last crash | `CrashWatch.java`, `Tombstone.java` | Why the system says the process ended, the stack of the crash, and the last 200 lines of that run's log |
| The play log | `app/debug/play_log.cpp` | A line every half minute with the speed, the slowest second, the load, the memory, the heat and battery and where the play is, a line for each long stop, and the warnings of the log |

After an end that nobody asked for, the launcher asks once whether to report it. On Android 11 and later the system's own record says why a process ended (`getHistoricalProcessExitReasons`), with the stack of a crash in native code from Android 12 on. On Android 10 a marker that a game session leaves behind says only that it did not end by itself.

The numbers after `libmain.so` in a stack are addresses in that library, and the letters in brackets are its build ID. `llvm-symbolizer` of the NDK turns them into lines of the source with the library as it was built, before the package strips it: `build/android-arm64/app/libmain.so`. Keep that file of every release.

The play log can be switched off in the settings (Advanced, Tools, Play log).

## What works and what does not

- Built and packaged: the whole program for arm64 with all three game modules (`libmain.so`, about 33 MB without debug information), SDL, the Java part and the program's files. The package is about 42 MB, 4 MB of it for the movies. The license texts are in it too (`assets/LICENSE.txt` and `assets/licenses/`).
- Tried on a Pixel 8 Pro (Android 17, Mali-G715), the phone that most of the tests ran on: the launcher and its settings, preparing the graphics, and in Episode I the title screen, loading a save of version 0.1.1, walking in the first scene, a battle, the settings over the game, leaving a session and coming back, quitting to the launcher, and the screen that reports a problem.
- On a Samsung Galaxy Note 20 5G (Adreno 650) versions up to 0.4.2-android4 [open to an empty dark screen](https://github.com/RustySwitchBlade/zohardroid/issues/1). The likely cause is a fault of Qualcomm's graphics drivers, which skip a pass that only resolves a multisampled picture and draws nothing: the one that finished the menus was such a pass (`resolve_layer` in `base/render/gpu/zr_gpu_styled.cpp`). It draws something since 0.4.2-android5. With a driver made to skip such passes, the emulator showed the same empty screen before and the menus after. The player who reported it confirmed that 0.4.2-android6 opens on that phone. In 0.4.3-android10 Episode I [crashed there at the start](https://github.com/RustySwitchBlade/zohardroid/issues/2) with some lighting settings, and ran for a player once those were switched off. With 0.4.3-android11 and a custom driver (Turnip T31v2, two others too) the player has all graphics settings on without a crash, at about 16 pictures a second at 1706 x 720 (36 ms of graphics work a picture), and importing saves worked.
- Not tried yet: a real gamepad, playing the whole story, Episodes II and III, a real memory card, and 0.4.3-android12 or later on a Snapdragon phone.
- Version 0.4.2 on the emulator of the Android SDK (Android 14, graphics in software, so about one picture a second): the launcher, leaving it and coming back, preparing the graphics, Episode I's title screen and a first scene of the field, and the reports of problems.
- Touch controls in a game session (`TouchControls.java`, `ZoharPadBridge.java`): a directional pad, two sticks with their buttons (L3 and R3), face buttons, shoulders and triggers, Select and Start, which the program sees as a gamepad, and a small Zohar at the top that opens the settings over the game (Escape). While the settings are open the pad makes way and touches act as a pointer.
- *Move, resize and hide the buttons*, first in the Controls settings of the launcher and over a game: each control is dragged to its place, made larger or smaller (30 to 180 %), fainter down to not being seen at all, or taken away. With none chosen, size and opacity change all of them. The four face buttons are one control. The symbol for the settings stays: it cannot be hidden and keeps 20 % of its opacity. The choices are in `config/touch-controls.txt` (`TouchLayout.java`), measured from the nearest edge, so that they fit another screen too.
- *Floating sticks* (`input.touch_floating`, off by default): a finger that lands beside every control on the left or right half of the screen, below its top quarter, takes the stick of that side, whose middle is then where the finger came down.
- *Notification size* in the Achievements settings (`achievements.size`): 50 to 300 %, by default 175 % on a phone and 100 % on a computer.
- The launcher and the settings show buttons to tap instead of the names of keys, and their lists follow the finger. With a real gamepad they show its buttons.
- *Confirm and back buttons*, below that in the Controls settings: whether Cross or Circle confirms, for the games and for the menus. The signs the game shows follow.
- A monitor on the screen in a game session: pictures a second, processor (of all its cores), graphics card and memory. A touch opens or folds it.
- The gamepad on the screen fades out when nobody has touched it for a while or a controller is used, and a touch anywhere brings it back (*Settings > Controls > Hide when not used*, `input.touch_fade`, 10 seconds by default).
- Cheats in the settings (Gameplay, Cheats), off by default: full HP and EP, unlimited EP for the party alone (`cheat.infinite_ep`), maximum money, maximum tech, ether and skill points, level 99, 99 of every item, and in Episode I 6 AP at the start of each battle or of every turn, for the party alone (`cheat.start_ap`, `cheat.max_ap`). Not confirmed on a device yet.
- Since 0.4.2-android8, tried on the emulator (Android 14, graphics on a real card), with a disc image put together from converted data of Episode I. On a Pixel 8 Pro the update from android5, a full-screen movie at its own speed, and battle 2.1 at 60 pictures a second (slowest second 55, at 42 °C) were tried too:
  - Movies, both kinds of Episode I, at their own speed and with sound.
  - Converting a disc on the device from an `.iso` and a `.chd` in the folder Download: leaving the app meanwhile, the app being ended in the middle and going on from there, and playing from the result. Since 0.4.2-android9 also from a `.7z`: on a Pixel 8 Pro a whole real disc (6.9 GB packed, 8.5 GB unpacked) in 15 minutes, read from a computer over Wi-Fi at about 11 MB a second, with all 9,188 files the same as those a computer makes; on the emulator a disc of the same size, stopped in the middle of a movie and continued. Not tried: a USB drive, and the discs of Episodes II and III.
  - The check for a new release (`app/update/update.cpp`): at each start of the launcher, unless it is switched off in the settings, it reads the list of this fork's releases from GitHub's API and offers to open the page of a newer one. Some of the releases here are marked as pre-releases, which the address the version for a computer asks leaves out.
  - Achievements: the module is in the package (`libzohar-achievements.so`) and is loaded when a game starts with achievements switched on, when the player signs in, and for the list of the Achievements screen. Its requests, and the one of the check above, go through the system's own classes (`app/android_http.h`, `Http.java`), over HTTPS only. The sign-in token is in the app's private storage, not on the shared one. Signing in and unlocking have not been tried.
  - A Missing Year: the original project plays it with a library of its own, `zohar-flash`, which is not built for Android. The launcher shows its entry only when the package has it.
  - Android versions that make the network a permission of its own (as on the Pixel these tests ran on) can leave it off after an update: then neither gets an answer, and the rest works.
- 0.4.3-android10 holds version 0.4.3 of the original. The pictures of battles 1.1 and 16.1, the field place `cf0210` and the event `ev1010` are the same as those of 0.4.2-android9, with and without effects (compared on a computer, drawn its own way and the phone's). Tried on the emulator: the update over 0.4.2-android9, *Cutscene aspect ratio* changed by touch during an event, and battles 2.1 and 16.1 with every effect. On a Pixel 8 Pro: the same update, the scene `cf0210` and battle 2.1 with the effects above at a mean of 60 pictures a second (slowest second 52, in an attack at 810 lines and 38 °C), and the movie and the event of `ev1010` in 4:3 with 16:9 chosen for the game. A start without saved shaders took 59 seconds.
- 0.4.3-android11 comes out of a long test. On a Pixel 8 Pro, with an earlier build of it, *Steady 60 fps*, 1080p chosen and every effect that this setting leaves on: 30 minutes, 24 changes of place, 18 battles that the game's pilot won, and 21 automatic saves, all without a crash, at a mean of 57 pictures a second and 41 to 46 °C. The memory grew from 1.1 to 2.5 GB. Since then the pools of command buffers give theirs back, and in the first 15 minutes of the same play with the published version (10 places, 8 battles won, a mean of 57 pictures a second) it grew from 1.0 to 1.6 GB. Then nobody pressed a button for 25 minutes, and it stayed there. Much of it is held by the large blocks in which the graphics library takes its memory (`ZOHAR_MEMORY_BLOCKS`), not used. On the emulator:
  - Saving in a slot and loading it again by touch, and *Continue* from the automatic save.
  - The app ended in the middle of writing a save, six times: the old save and its backup were whole each time. A save cut in half: its backup was loaded.
  - Full storage: the old saves stay, and a note says that the automatic save failed.
  - The save on leaving (`autosave_leave`, `x1_autosave_behind`): made when there is no automatic save yet, when it is this game's own, and after *Continue* from it; not made when the one on the disk is newer than the save this game was loaded from or has more play time, tried with an older slot loaded on the game's own screen. The app was ended 1.5 seconds after the Home key, and the save was there.
  - The play time stands still while the app is left (`x1_play_held`): with 60 seconds outside it grew by 8 instead of 68.
  - The first press of L2 and of R2 on the screen reaches the game.
  - The protection against drivers that crash (see [above](#graphics-drivers-that-crash)), before its last corrections: 14 cases with crashes made on purpose, with the app closed or ended meanwhile, and with the driver of the Galaxy Note 20 5G faked. Not tried on a Snapdragon phone.
- 0.5.0-android16 holds version 0.5.0 of the original, apart from two things that are left out on phones: its smooth edges of the soft focus (`ZOHAR_NO_DEPTH_FEATHER`), and the Flash player for *A Missing Year*, whose library is not built for Android. Its own changes: the choices for the touch controls and the size of the achievement notices (above), faster cutscenes on slow phones (part of *Faster drawing*: `ZOHAR_NEAR_BLUR`, `ZOHAR_AUX_FIRST`, `ZOHAR_DROP_UNSEEN`, `ZOHAR_KEPT_ROWS`, each a switch of its own), and a line in the play log for each stutter with its cause.
- 0.4.3-android15 is about speed on slow phones again (part of *Faster drawing*, each way with a switch of its own, see [above](#steady-60-fps)) and brings the sharp letters of Episode I (`video.sharp_text`, [Image replacement](../docs/base/texture-replacement.md#sharp-letters)). Pictures a second on an Umidigi A3S (PowerVR GE8300) with *Frame rate* 60, 0.4.3-android13 and this version: `cf1520` 46 and 59, `cf0210` 37 and 58, battle 1.1 39 and 51, `cf0160` 36 and 51, `cf2510` 30 and 51; `cf1510`, `cf1210`, `cf0850` and `cf2130` 58 to 59 now. The 3D part of the event `ev1010` has 31 to 40: 1,600 draws a picture, most of them particles of two triangles. What changed: framebuffers are kept on PowerVR, the vertex stage's rows are computed by two helper threads and leave out what lies beside the picture, the soft focus is one pass instead of three over a target of 8 bits a color, and draws with fog, without a texture or without color have short programs. Compared on a computer, with each of these ways off and on: all pictures the same but for the 8 bits (a level of 255 nearly everywhere) and the soft focus (over 99 % of the pixels within two levels). Test runs of the whole program: only the known failures.
- 0.4.3-android14, tried on the emulator: the game left with the Home key 0 to 2.5 seconds after its start (18 times), five times in a row, and for 12 seconds; the launcher 0 to 2 seconds after its start (14 times, and 8 times as on a phone with little memory); each time it was there again with its picture. 0.4.3-android12 crashed at five of six such moments. The fading of the touch controls, and that they go for a controller, with events made by Android's `input` tool. The start on PowerVR's Rogue chips and the lighting there were tried on the Umidigi A3S: ready after 3.7 seconds the first time and 2 to 2.5 later, 26 before.
- 0.4.3-android13 lays the soft focus of Episode I over the picture in fewer passes (`ZOHAR_SOFT_LAYERS`, part of *Faster drawing*). The effect is a few layers (six in these places), each a copy of the picture mixed back over it moved by a pixel, behind a depth (`DefocusMainType01`); a copy ended the render pass every time. The renderer recognises such layers when they follow one another (`join_soft_layers` in `zr_frame.cpp`) and lays two in each image pass (`soft_layers` in `picture.wgsl`): 15 passes a picture became 6. Only at the console's resolution, without the extra effects. Pictures a second on the Umidigi A3S with 0.4.3-android12 and with this version: `cf2510` 17 and 30, `cf0160` 20 and 30, `cf1510` 22 and 30, `cf1210` 22 and 30, `cf1520` 25 and 30. In six places, 180 pictures, no color was more than one level of 255 off, in at most 6.4 % of the pixels. `test_zr_soft_layers` compares both ways with a picture computed layer by layer. On the Pixel 8 Pro, where these places ran at full speed already, the graphics chip needs 3.3 ms instead of 3.7 for a picture of `cf0160`.
- 0.4.3-android12 is about speed on slow phones (*Faster drawing*, `display_faster_drawing` in `app/settings/display.cpp`, on by default). Pictures a second on an Umidigi A3S (Android 10, PowerVR GE8300, 2 GB of memory) at the console's resolution without effects, before and after: field place `cf0210` 8.5 and 30, field place `cf0110` 14 and 30, battle 1.1 8 and 30, battle 16.1 10 and 30, the first dialogue of `ev1010` 9 and 29. The heaviest attack of battle 16.1 took 156 ms a picture and takes 35; in five minutes of that battle the slowest five seconds had 22 pictures a second instead of 5, at 31 °C. Seven more field places (`cf0610`, `cf0850`, `cf1050`, `cf2020`, `cf2130`, `cf3010`, `cf1010`) hold 30. Three stay below: `cf0160` 20 (4 before), `cf1510` 22 (10 before) and `cf2510` 17 (8 before). What changed:
  - Volume shadows mark their pixels in the stencil buffer (`ZR_MASKTEST_ONCE`) instead of copying the picture for each of up to 24 parts, which ended the render pass each time: 58 passes a picture became 8.
  - The strips of a model that share their draw go through the vertex stage on the processor as one row, four vertices at a time with NEON (`draw_row`, `zr_scene_four.inc`): 11,017 strips a picture became 179 rows. On phones whose graphics chip runs the vertex stage this changes nothing.
  - Short pixel programs for draws with an alpha test and without a texture, whose options are worked out once a draw (`short_uniform`).
  - A picture that is late is shown at once, not at the next even field of a television.
  - Compared on a computer that draws as such a phone does, in 11 scenes: at most 20 of 229,376 pixels differ from 0.4.3-android11, and none with *Faster drawing* off.
  - On the Pixel 8 Pro, whose graphics chip runs the vertex stage: ten minutes through 8 places and 8 battles with the effects on at 1080p, 58 to 60 pictures a second, no crash; memory 1.0 to 1.5 GB, as before. One place with *Faster drawing* off: 60.
  - The data on a memory card were tried on the emulator (Android 14) with a virtual card of 8 GB: converting to it, playing from it, the card taken out and put back, and a card formatted as FAT32. Not with a real card.
- The changes for graphics drivers in 0.4.3-android11 on an Umidigi A3S (Android 10, PowerVR GE8300, 2 GB of memory): the menu is there after 1.2 to 1.5 seconds (8 of 8 starts) and the title screen after 26 to 30 seconds (5 of 5 starts), at every start, since no shaders are saved there. The launcher takes 146 to 179 MB instead of 303. The field place `cf0210`, battle 1.1 and the event `ev1010` run at 6 to 9 pictures a second. With ambient occlusion the game ends or stands still. Not tried there: a long session.
- Known to be missing:
  - **The launcher's artwork runs** (hidden runs of the game that take pictures) are left out.
