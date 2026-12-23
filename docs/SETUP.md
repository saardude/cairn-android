# Setting up Cairn on Android

Recomp built by **Saardude**.

Unofficial. It contains nothing of the game: you need your own copy of **Cairn for Windows from Steam, version 1.1.638**.

## What you need
- An Android 11 or newer handheld with a 64-bit ARM processor and Vulkan. Built and tested on the AYN Thor Pro (Snapdragon 8 Gen 2, 12 GB) only.
- 12 GB for the game folder (internal storage or SD card) and 4.5 GB of free internal storage during setup. About 1.2 GB of that stays in use.
- An internet connection once, for 10 MB from Unity.
- A charger. Setup keeps the processor busy for about half an hour.

## Steps
1. **On your PC**, right-click Cairn in Steam, then *Manage > Browse local files*. Copy the whole `Cairn` folder to the handheld.
2. **Install the launcher** (the APK from the releases page) and open it.
3. **Setup > Allow**: turn on access to all files for the launcher, then go back.
4. **Choose folder**: the launcher looks for your copy by itself. Pick it, or browse to it.
5. **Start**. You can turn the screen off. If it is interrupted, start it again and it goes on where it was.
6. **Play**.

Keep the Cairn folder: the game reads its data from it while you play.

## Updating
1. Install the new APK over the old one. Don't uninstall the old version: Android deletes your saves with it.
2. Open the launcher and press **Update**. This usually takes less than a minute. When the translator itself changed, everything is built again, which takes about half an hour; the [update log](../CHANGELOG.md) says so.

Your saves, settings and Cairn folder stay as they are.

## Settings
Picture size, detail and vibration are the game's own settings, so they are the same in the launcher and in the game's menu. The picture mode, the frame rate limit and the second screen are the launcher's.

| Picture | |
|---|---|
| **Smooth+** (default) | Made for smooth movement. Grass, trees and black outlines stay; the 3D picture is drawn at 90%. |
| Smooth | Drawn at full size, with less grass and no black outlines. The outlines also draw some of the cracks in the rock. |
| Original | The game's own picture. |

Walls keep their full detail in all three. The second screen changes the mode while you play.

## Saves
Saves stay on the device; there is no Steam Cloud. The launcher copies them to `Documents/Cairn saves` each time you come back to it, and keeps the ten latest. **Saves** puts one back.

## If something goes wrong
- *"... is from another version of Cairn"*: the game was updated or a file was damaged while copying. Compare the version in Steam and copy the folder again.
- *Setup ended unexpectedly*: usually too little memory. Close other apps and start again; finished work is kept.
- *"Your Cairn folder can't be found"*: put the SD card back in, or choose the folder again.

- *The game stutters or stops*: turn on **Performance log** in Settings, play until it happens, then press **Copy the log to Documents/Cairn log** and attach the files to an issue on GitHub. They hold times, load and temperature, and messages from the game; look through them before you share them.

## What setup does
It checks your files, translates the game's Windows machine code to C and compiles it for this processor, takes the Android version of the engine from Unity's own download, and links it all together. The result stays in the app's private folder. Please don't share it: it is made from the game.
