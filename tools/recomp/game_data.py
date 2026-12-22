"""Adds Cairn's core data to an APK, for the player's own use on their own device.
python -I game_data.py <Cairn_Data> <Unity's Android 'unity default resources'> <base.apk> <out.apk> <classes.dex> <lib folder>
With - for the base, the dex file and the folder the result holds only the data: the launcher keeps it in its own folder."""
import os, struct, sys, zipfile
data, default, base, out, dex, libs = sys.argv[1:7]


def for_android(b):
    """Asset files record the platform they were built for: Windows (19) becomes Android (13)."""
    b = bytearray(b); assert struct.unpack_from(">I", b, 8)[0] == 22; z = b.index(0, 48)
    assert struct.unpack_from("<I", b, z + 1)[0] == 19; struct.pack_into("<I", b, z + 1, 13); return bytes(b)


read = lambda p: open(os.path.join(data, p), "rb").read()
with zipfile.ZipFile(out, "w") as o:
    if base != "-":
        with zipfile.ZipFile(base) as i:
            for n in i.infolist(): o.writestr(n, i.read(n))
        o.write(dex, "classes.dex", zipfile.ZIP_DEFLATED)
    for l in os.listdir(libs) if libs != "-" else (): o.write(os.path.join(libs, l), "lib/arm64-v8a/" + l, zipfile.ZIP_STORED)
    put = lambda n, b: o.writestr("assets/bin/Data/" + n, b, zipfile.ZIP_STORED)
    for f in ("globalgamemanagers", "globalgamemanagers.assets", "level0", "resources.assets", "sharedassets0.assets"): put(f, for_android(read(f)))
    for f in ("globalgamemanagers.assets.resS", "resources.assets.resS", "RuntimeInitializeOnLoads.json", "ScriptingAssemblies.json"): put(f, read(f))
    put("Resources/unity_builtin_extra", for_android(read("Resources/unity_builtin_extra")))
    put("Resources/unity default resources", open(default, "rb").read())
    put("unity default resources", open(default, "rb").read())
    for d, _, fs in os.walk(os.path.join(data, "il2cpp_data")):
        for f in fs: p = os.path.relpath(os.path.join(d, f), os.path.join(data, "il2cpp_data")).replace("\\", "/"); put("Managed/" + p, read("il2cpp_data/" + p))
    guid = [l for l in read("boot.config").decode().split() if l.startswith("build-guid")][0]
    put("boot.config", f"gfx-enable-gfx-jobs=0\nwait-for-native-debugger=0\nhdr-display-enabled=0\ngc-max-time-slice=3\n{guid}\nandroidStartInFullscreen=1\nandroidRenderOutsideSafeArea=1\n".encode())
    put("unity_app_guid", guid.split("=")[1].encode())
print(out, round(os.path.getsize(out) / 1e6), "MB")
