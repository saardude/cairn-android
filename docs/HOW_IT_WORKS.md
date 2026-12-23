# How it works

Cairn is a Unity 6 game (6000.0.72f1). Its C# code was compiled by Unity's IL2CPP to Windows x86-64 machine code, in `GameAssembly.dll`. That file and the sound library are the only large parts that are tied to a PC. The engine exists for Android, and the game's data can be read by it.

So the port has three parts:

1. **The game code is translated.** `tools/recomp/x64toc.py` turns each of the 250,701 functions in `GameAssembly.dll` into C that does the same to a set of registers and memory. Clang compiles that to ARM. Names, addresses and layout stay as they were, so `runtime/` can replace or call any function by its address.
2. **The engine is Unity's own.** Its Android player loads the translated code as `libil2cpp.so`. Calls between the ARM engine and the translated code go through `runtime/bridge.c`, which converts the Windows calling convention to ARM's.
3. **Windows is replaced by a small library.** `runtime/win32_android.c` has the Windows functions the code asks for. `unwind.c` does Windows exceptions, `sync_android.c` events and waiting, `sound_android.c` WASAPI on top of AAudio.

The Wwise sound library and four effect libraries are translated in the same way.

## On the device
The launcher carries a compiler (Zig, which contains Clang and LLD) and Python. `tools/recomp/convert.py` does the work:

| Step | What happens |
|---|---|
| Check | eight files are compared with version 1.1.638 |
| Unity | two parts of Unity's Android Support installer, 9.5 MB, are fetched from Unity's server and unpacked |
| Translate | machine code to about 1.5 GB of C |
| Compile | C to ARM; this is most of the half hour |
| Link | everything becomes one library; Unity's Java code is converted with D8 |

A stopped setup goes on where it was. After an update of the launcher only the changed part is made again, unless the translator itself changed.

The built game stays in the app's private folder. The 12 GB of data is read from the player's own folder.

## Things that needed care
- **Memory order.** x86 promises more about the order in which other threads see writes than ARM does. The translated code uses ARM's acquire and release instructions for ordinary memory accesses. These trap on some unaligned addresses, so the functions known to do that (`unaligned.txt`) are compiled in another way, and the rest is repaired in a signal handler.
- **Garbage collection.** The collector looks for pointers on each thread's stack and in its registers, so the translated registers have to be somewhere it looks.
- **What was missed.** Places that still trap are mended while the game runs: after some hundred traps the instruction is replaced by a jump to one that does not trap (`untrap.h`).
- **Programs in an app.** Android lets an app start programs only from its library folder. That is why the compiler and Python are packed as `lib*.so`.

## Making it faster
`runtime/` changes some of what the game and the engine do:

| File | What it does |
|---|---|
| `picture.h` | the three picture modes |
| `walls.h` | climbable rock has its own detail distance, so savings on trees and props don't reach it |
| `ahead_vk.h`, `holes.h` | draw the depth of the rock first, so what is hidden costs less |
| `cheaper.h` | shorter ways for frequent calls; in Smooth+ some scripts that only show things run less often |
| `faster.h` | the distance calculation of the ropes, four points at a time |
| `wakes.h` | engine threads wait a moment before they sleep, and are not woken when they are awake |
| `engine_fast.h` | one search of the engine, with a memory of the last result |

## Checking it
- `run_difftest.sh` runs original functions and their translation with the same random input on a PC and compares registers and memory. `run_difftest_arm.sh` repeats it on the device.
- `run_arm.sh` starts the translated runtime on the device and makes 20 checks: classes, exceptions, threads, garbage collection, calls to and from the engine.

## Another version of the game
Addresses change with every update of the game. The ones in `runtime/game_patches.c`, `runtime/companion_android.c`, `genimage.py`, `unaligned.txt`, `plain.txt` and the checksums in `convert.py` have to be found again.
