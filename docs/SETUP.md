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

## Settings
Picture size, detail and vibration are the game's own settings, so they are the same in the launcher and in the game's menu. The frame rate limit and the second screen are the launcher's.

## Saves
Saves stay on the device; there is no Steam Cloud. The launcher copies them to `Documents/Cairn saves` each time you come back to it, and keeps the ten latest. **Saves** puts one back.

## If something goes wrong
- *"... is from another version of Cairn"*: the game was updated or a file was damaged while copying. Compare the version in Steam and copy the folder again.
- *Setup ended unexpectedly*: usually too little memory. Close other apps and start again; finished work is kept.
- *"Your Cairn folder can't be found"*: put the SD card back in, or choose the folder again.

## What setup does
It checks your files, translates the game's Windows machine code to C and compiles it for this processor, takes the Android version of the engine from Unity's own download, and links it all together. The result stays in the app's private folder. Please don't share it: it is made from the game.
