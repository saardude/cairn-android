<img src="docs/icon.png" width="110" align="right" alt="">

# Cairn for Android (Native Recomp, with Dual Screen companion)

An unofficial native Android port of [Cairn](https://store.steampowered.com/app/1588550/), made for the AYN Thor. Recomp built by **[Saardude](https://github.com/saardude)**.

[![Available on Recompa](https://recompa.app/badge-en.svg)](https://recompa.app/port/cairn-for-android/)

**You need your own copy of the game.** The app contains no game files. It takes the Windows version you bought on Steam and turns it into one that runs on your handheld, on the handheld itself. There is no emulation of Windows or of a PC processor while you play.

![The launcher](docs/launcher.png)

## What works
- The game with sound, controller and vibration, saving and loading. It has been played through the opening and the first climbs outside, not to the end
- **Second screen** on the AYN Thor: condition, bag, route and camp on the lower screen. It can be turned off
- **Three picture modes**: Smooth+ (the default, made for smooth movement), Smooth and Original
- Settings for picture size, detail, frame rate limit and vibration
- Automatic copies of your saves

## The second screen
On the AYN Thor, the lower screen shows what Aava carries while the upper one shows the mountain. It follows the game by itself, and you can tap it without losing the controller.

<table>
<tr>
<td width="50%"><img src="docs/screen_climb.png" alt="Climb page of the second screen"><br><b>Climb</b>: health, food, water, warmth, fingers, weather and quick actions</td>
<td width="50%"><img src="docs/screen_bag.png" alt="Bag page of the second screen"><br><b>Bag</b>: your backpack, with what you can do with each item</td>
</tr>
<tr>
<td width="50%"><img src="docs/screen_route.png" alt="Route page of the second screen"><br><b>Route</b>: the line you climbed so far</td>
<td width="50%"><img src="docs/screen_camp.png" alt="Camp page of the second screen"><br><b>Camp</b>: everything you can do in a bivouac</td>
</tr>
</table>

[What each page does](docs/SECOND_SCREEN.md). The pictures are from the port running on a Thor Pro.

## What you need
- **Cairn for Windows from Steam, version 1.1.638.** Other versions are refused, because the port knows the game code by its addresses.
- An Android 11 or newer handheld with a 64-bit ARM processor (ARMv8.4 or newer) and Vulkan. **Only the AYN Thor Pro (Snapdragon 8 Gen 2, 12 GB) has been tested.** Less memory may not be enough to build the game.
- 12 GB for the game folder and 4.5 GB of free internal storage during setup.

## Install
1. Download the APK from [Releases](../../releases) and install it.
2. Copy your `Cairn` folder from Steam to the handheld.
3. Open the launcher and follow **Setup**. Building took 29 minutes on the Thor Pro.

[The setup guide](docs/SETUP.md) has every step and what to do when something goes wrong.

## Update
Install the new APK over the old one, open the launcher and press **Update**. From 0.1 to 0.2 this takes less than a minute on the Thor Pro. Don't uninstall the old version first: Android deletes your saves with it. If you installed with [Recompa](https://recompa.app/port/cairn-for-android/), it shows new versions by itself.

[What changed in each version](CHANGELOG.md)

## Good to know
- At 1280 x 720 on Low with Smooth+, expect about 33 to 43 fps in demanding places on the Thor Pro.
- Android may close the game soon after you go to the home screen. Save first.
- The first half minute after loading a save can stutter.
- Saves stay on the device. There is no Steam Cloud.
- Not tested yet: a game folder on an SD card, putting back a save from the launcher, stopping and resuming setup, changing settings from the launcher, and some actions on the second screen.

## How it works
The game's machine code is translated to C and compiled for ARM. Unity's own Android player, which the launcher gets from Unity, runs the result. [The technical guide](docs/HOW_IT_WORKS.md) explains it, and [this page](docs/BUILDING.md) tells how to build the launcher.

## Legal
Cairn is made by The Game Bakers. This project is not made, supported or approved by The Game Bakers, Unity or Audiokinetic. Please buy the game. Don't share what the launcher builds: it is made from the game.

The source in this repository is under the [MIT licence](LICENSE). The app also contains Zig, LLVM/Clang, Python, Capstone, pefile, D8 and parts of the Android NDK, under [their own licences](licences).
