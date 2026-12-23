# Update log

## 0.2 (2026-12-23)
Smoother play, a new default picture mode, and walls you can read from the ground.

**Updating from 0.1:** install the new APK over the old one, open the launcher and press **Update**. This usually takes less than a minute; the half hour of building is not repeated. Your saves and your Cairn folder stay as they are. Don't uninstall the old version: Android deletes the saves with it.

### New
- **Three picture modes**, in the launcher's settings and on the second screen, where you can change them while you play:
  - **Smooth+** (the new default): made for smooth movement. Keeps the grass, trees and black outlines, draws the 3D picture at 90% of its size, and does some work you don't see less often.
  - **Smooth**: every pixel at full size, with less grass and no black outlines. The outlines also draw some of the cracks in the rock.
  - **Original**: the game's own Low setting, as in 0.1.
- **An Update button** on the launcher's first page when a new version needs one.
- **A performance log**, off by default, for reporting a problem. It stays on your device.

### Better
- **Walls keep their full detail at any distance** in all three modes, so the route you plan from the ground is the rock you climb.
- **Less work for the processor**, mostly while climbing: faster rope calculations, cheaper waking of the engine's threads, and shorter ways between the game and the engine.
- **Repairs while you play:** slow memory accesses in the translated code are found and mended as the game runs.
- **Sound:** gaps fade out and in instead of clicking, and the sound keeps more in reserve after one.
- **The slow first minute** after loading a save is shorter, because the game makes room in memory first.

### Good to know
- 60 fps is not reached in demanding places. On the AYN Thor Pro, Smooth+ measured about 33 to 43 fps in the ones tried for this version: climbing, and the open view at the first bivouac.
- Only tested on the AYN Thor Pro, in the first part of the game.
- Android may close the game soon after you go to the home screen. Save first.

## 0.1 (2026-12-22)
First public version: the game with sound, controller, vibration and saves, the second screen of the AYN Thor, and a launcher that builds the game from your own copy.
