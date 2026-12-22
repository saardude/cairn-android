"""Packs what the launcher needs to convert a player's copy on the device: our sources and other people's free tools. Nothing of the game, Unity or Wwise.
python -I pack_kit.py <work> <folder with base.apk, dex/, gdex/, lib/> <version>       -> <folder>/u.apk"""
import glob, hashlib, os, sys, zipfile
W, T, V = sys.argv[1:4]; N = glob.glob(W + "/tools/ndk/*/toolchains/llvm/prebuilt/windows-x86_64")[0]; files = {}
def tree(root, to, keep=lambda p: True):
    for d, _, fs in os.walk(root):
        for f in fs:
            p = os.path.relpath(os.path.join(d, f), root).replace("\\", "/").replace(os.sep, "/")
            if keep(p): files[to + "/" + p] = os.path.join(d, f)
tree(W + "/device_tools/lib", "py/lib", lambda p: "__pycache__" not in p)
tree(glob.glob(W + "/dl/zig_arm/x/*/lib/include")[0], "zig/include", lambda p: not any(x in p for x in ("cuda", "openmp", "hlsl", "ppc", "opencl", "intrin.h")) or p.startswith("arm"))
tree(N + "/sysroot/usr/include", "ndk", lambda p: not p.startswith(("c++/", "arm-linux", "i686", "x86_64", "riscv64")))
for f in "convert genimage pool reglocal x64toc unaligned icalls exports patch_engine game_data".split(): files[f"tools/{f}.py"] = f"tools/recomp/{f}.py"
for f in ("unaligned.txt", "plain.txt"): files["tools/" + f] = "tools/recomp/" + f
for f in "host_android win32_android plugins_android unwind il2cpp_tests bridge bridge_tests game_patches sync_android sound_android rumble_android companion_android engine_android".split(): files[f"runtime/{f}.c"] = f"runtime/{f}.c"
for f in glob.glob("runtime/*.h"): files["runtime/" + os.path.basename(f)] = f
for f in ("crtbegin_so.o", "crtend_so.o", "libc.so", "libm.so", "libdl.so", "libaaudio.so"): files["link/" + f] = f"{N}/sysroot/usr/lib/aarch64-linux-android/30/{f}"
files["link/builtins.a"] = glob.glob(N + "/lib/clang/*/lib/linux/libclang_rt.builtins-aarch64-android.a")[0]; files["link/unwind.a"] = glob.glob(N + "/lib/clang/*/lib/linux/aarch64/libunwind.a")[0]
files["d8.jar"] = W + "/device_tools/d8_android.jar"; files["unity.json"] = "tools/unity/unity_6000.0.72f1.json"; files["game.dex"] = T + "/gdex/classes.dex"
h = hashlib.sha256()
with zipfile.ZipFile(T + "/kit.zip", "w", zipfile.ZIP_DEFLATED, compresslevel=6) as z:
    for n in sorted(files):
        b = open(files[n], "rb").read(); h.update(n.encode() + b); z.writestr(zipfile.ZipInfo(n), b, zipfile.ZIP_DEFLATED)
version = f"{V}-{h.hexdigest()[:8]}\n"
with zipfile.ZipFile(T + "/base.apk") as i, zipfile.ZipFile(T + "/u.apk", "w", zipfile.ZIP_DEFLATED, compresslevel=6) as o:
    for n in i.infolist(): o.writestr(n, i.read(n))
    o.write(T + "/dex/classes.dex", "classes.dex"); o.write(T + "/kit.zip", "assets/kit.zip", zipfile.ZIP_STORED)
    o.writestr("assets/version.txt", version); o.writestr("assets/kit_files.txt", str(len(files))); o.write("android/launcher/notices.txt", "assets/notices.txt"); o.write("android/launcher/repository.txt", "assets/repository.txt")
    for l in sorted(os.listdir("licences")): o.write("licences/" + l, "assets/licences/" + l)
    for l in ("libzig.so", "libpythonmain.so", "libpython3.14.so"): o.write(f"{T}/lib/arm64-v8a/{l}", "lib/arm64-v8a/" + l)
print(len(files), "files in the kit,", round(os.path.getsize(T + "/kit.zip") / 1e6, 1), "MB; version", version.strip())
