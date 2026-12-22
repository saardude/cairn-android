"""Turns a player's own copy of Cairn into the files the launcher runs, on the device itself.
usage: convert.py <kit> <game folder> <work folder> <result folder> <app's external folder> <zig> [check]
<kit> is what build_launcher.sh packs; <work>/unity_*.bin are the parts of Unity's own Android Support that the launcher downloaded (kit/unity.json says which).
Prints "@<step> <done> <all>" for the launcher's progress bar, "! <text>" when it stops. An interrupted conversion goes on where it was; after an update
of the launcher only what changed is made again."""
import hashlib, json, lzma, os, re, shutil, subprocess, sys, time
from concurrent.futures import ThreadPoolExecutor

KIT, GAME, WORK, RESULT, EXTERNAL, ZIG = sys.argv[1:7]
TOOLS, DATA = KIT + "/tools", GAME + "/Cairn_Data"
SOUND = {"AkUnitySoundEngine": 0x7400000, "AkConvolutionReverb": 0x7760000, "AkSynthOne": 0x77c0000, "MasteringSuite": 0x7800000, "AkMotion": 0x7850000}
KNOWN = {                                                               # version 1.1.638: addresses in the runtime are for exactly these files
    "GameAssembly.dll": "50659454dd45a5f0656d0c5acfd35c06fe7b381f0e33c73987a1ef186dc0095d",
    "Cairn_Data/il2cpp_data/Metadata/global-metadata.dat": "7dbfbea4455671028202d07e60d453c13296f6c1502e69f2c668c56c8d26d9f4",
    "Cairn_Data/globalgamemanagers": "cb7f3b9e67dcf471c85ad091876d9ce0ef140ac68b3ce2e51cb9fbde07249e81",
    "Cairn_Data/Plugins/x86_64/AkUnitySoundEngine.dll": "5999ffaf1ea89303da0f7f0364df4c7fa78818de72e6f1ac3a449143549d3f93",
    "Cairn_Data/Plugins/x86_64/AkConvolutionReverb.dll": "deaaaf1f3a4cc21415b6fe9802312722fc19359da6a0f222fddf30e6cbd5cd69",
    "Cairn_Data/Plugins/x86_64/AkSynthOne.dll": "b5743ff490655b614c4dc6e2ac2901807868e74421926a2cc95dd5c81c9c5b61",
    "Cairn_Data/Plugins/x86_64/MasteringSuite.dll": "3c2800163830671cbb7c3e20a62a68f04bfcefb51a29f526b2c387a921f06df4",
    "Cairn_Data/Plugins/x86_64/AkMotion.dll": "086efd88b90c56d7d93de97a310b616afea7c678c80613dc9c625963238b91f1"}
CF = (f"-target aarch64-linux-android30 -march=armv8.4-a -mtune=cortex-x3 -fPIC -fvisibility=hidden -I{KIT}/runtime -I{WORK}/gen -fwrapv -fno-strict-aliasing -ffp-contract=off "
      f"-fno-asynchronous-unwind-tables -DRT_TSO=2 -DRT_IMG_SYMS=1 -O2 -w -nostdinc -isystem {KIT}/zig/include -isystem {KIT}/ndk -isystem {KIT}/ndk/aarch64-linux-android").split()
HOST = "host_android win32_android plugins_android unwind il2cpp_tests bridge bridge_tests game_patches sync_android sound_android rumble_android companion_android engine_android".split()


def stop(text): print("! " + text, flush=True); sys.exit(1)
def step(name, done=0, of=1): print(f"@{name} {done} {of}", flush=True)
def digest(p):
    h = hashlib.sha256()
    with open(p, "rb") as f:
        while b := f.read(1 << 20): h.update(b)
    return h.hexdigest()
def free_memory(): return int(re.search(r"MemAvailable:\s+(\d+)", open("/proc/meminfo").read())[1]) / 1e6      # GB
def run(args, **more):
    p = subprocess.run(args, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, **more)
    if p.returncode: stop(f"{os.path.basename(args[0])} {' '.join(map(os.path.basename, args[1:3]))} failed ({p.returncode}): " + p.stdout.decode(errors="replace")[-1200:])
    return p.stdout.decode(errors="replace")
def python(script, *args, show="", **env):
    p = subprocess.Popen([sys.executable, f"{TOOLS}/{script}.py", *map(str, args)], env={**os.environ, "PROGRESS": "1", **env}, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace")
    last = []
    for l in p.stdout:
        if l.startswith("@"):
            if show: k, a, b = l[1:].split(); step(k, a, b)
        else: last = last[-12:] + [l]
    if p.wait(): stop(f"{script} failed ({p.returncode}): " + "".join(last)[-1200:])
    return "".join(last)


def check():
    step("check")
    for k, (n, want) in enumerate(KNOWN.items()):
        if not os.path.isfile(f"{GAME}/{n}"): stop(f"{n} is missing. Choose the folder that holds Cairn.exe and copy it again if files are missing.")
        if digest(f"{GAME}/{n}") != want: stop(f"{n} is from another version of Cairn than 1.1.638 for Windows, or was damaged while copying.")
        step("check", k + 1, len(KNOWN))
    for f in ("resources.assets", "resources.assets.resS", "level0", "StreamingAssets/aa", "StreamingAssets/Audio"):
        if not os.path.exists(f"{DATA}/{f}"): stop(f"Cairn_Data/{f} is missing: the copy of the game is not complete.")


def unity():
    """Unity's installer is a chain of LZMA pieces; the launcher fetched the few that hold what is needed."""
    step("unity"); u = json.load(open(KIT + "/unity.json")); parts = {}
    for i, (a, b) in enumerate(u["ranges"]):
        d = open(f"{WORK}/unity_{i}.bin", "rb").read()
        if len(d) != b - a: stop("The download from Unity is not complete. Try again.")
        for k, at, n in u["chunks"]:
            if a <= at and at + n <= b: parts[k] = d[at - a:at - a + n]
    def unpack(p):
        q = p[0]; f = {"id": lzma.FILTER_LZMA1, "dict_size": int.from_bytes(p[1:5], "little"), "lc": q % 9, "lp": q // 9 % 5, "pb": q // 45}
        return lzma.LZMADecompressor(lzma.FORMAT_RAW, filters=[f]).decompress(p[5:])
    with ThreadPoolExecutor(4) as e: parts = dict(zip(parts, e.map(unpack, parts.values())))
    os.makedirs(WORK + "/unity", exist_ok=True)
    for name, at, size, want in u["files"]:
        k = at // u["size"]; b = b"".join(parts[j] for j in range(k, (at + size - 1) // u["size"] + 1))[at - k * u["size"]:][:size]
        if hashlib.sha256(b).hexdigest() != want: stop(f"{name} from Unity's download is damaged. Try again.")
        with open(f"{WORK}/unity/{name}", "wb") as f: f.write(b)
    step("unity", 1)


def stamp():
    h = hashlib.sha256(" ".join(CF).replace(KIT, "").replace(WORK, "").encode() + json.dumps(KNOWN).encode())
    for f in ("tools/genimage.py", "tools/x64toc.py", "tools/reglocal.py", "tools/unaligned.py", "tools/unaligned.txt", "tools/plain.txt",
              *("runtime/" + x for x in ("x86rt.h", "guest.h", "unaligned.h", "unaligned_end.h", "plain.h", "plain_end.h"))): h.update(open(f"{KIT}/{f}", "rb").read())
    return h.hexdigest()


def translate(mark):
    """The game's machine code and its sound library's -> C -> ARM code. This is nearly all the work, and stays as it is as long as <mark> does."""
    c, o, now = WORK + "/c", WORK + "/obj", lambda p: open(p).read() if os.path.exists(p) else ""
    if now(o + "/complete") == mark: return
    if now(c + "/complete") != mark:
        for d in (c, o): shutil.rmtree(d, ignore_errors=True); os.makedirs(d)
        cores = os.cpu_count() or 4; procs = max(2, min(cores, int(free_memory() / .9)))
        python("genimage", GAME + "/GameAssembly.dll", c + "/game", "all", 500, procs, show="yes", PART_MB="5")
        for k, (n, shift) in enumerate(SOUND.items()):
            step("sound", k, len(SOUND)); python("genimage", f"{DATA}/Plugins/x86_64/{n}.dll", f"{c}/{n}", "all", 150, min(4, procs), hex(shift))
        with open(c + "/game/modules.c", "w") as f:
            f.write('#include "guest.h"\n' + "".join(f"extern const guest_module module_{n};\n" for n in SOUND) + "const guest_module *const guest_modules[] = { " + "".join(f"&module_{n}, " for n in SOUND) + "0 };\n")
        python("unaligned", "mark", *(f"{c}/{d}" for d in ("game", *SOUND))); step("sound", 1)
        with open(c + "/complete", "w") as f: f.write(mark)
    jobs = [(f"{c}/{d}/{f}", f"{o}/{d}-{f[:-2]}.o") for d in ("game", *SOUND) for f in os.listdir(f"{c}/{d}") if f.endswith(".c")]
    size = {s: os.path.getsize(s) for s, _ in jobs}; total, done = sum(size.values()), 0
    todo = sorted((j for j in jobs if not os.path.exists(j[1])), key=lambda j: -size[j[0]]); done = total - sum(size[s] for s, _ in todo)
    def one(j): run([ZIG, "clang", *CF, "-c", j[0], "-o", j[1] + ".tmp"]); os.replace(j[1] + ".tmp", j[1]); return size[j[0]]
    with ThreadPoolExecutor(max(2, min(os.cpu_count() or 4, int(free_memory() / .5)))) as e:
        try:
            for n in e.map(one, todo): done += n; step("compile", done, total)
        except SystemExit: e.shutdown(wait=False, cancel_futures=True); os._exit(1)
    for d in ("game", *SOUND):
        for f in (os.listdir(f"{c}/{d}")):
            if f.endswith(".bin"): shutil.move(f"{c}/{d}/{f}", f"{o}/{f}")
    shutil.move(c + "/game/table.c", o + "/table.c")
    with open(o + "/complete", "w") as f: f.write(mark)
    shutil.rmtree(c)


def finish(mark):
    o, g, new, u, L = WORK + "/obj", WORK + "/gen", RESULT + ".new", WORK + "/unity", KIT + "/link"
    shutil.rmtree(new, ignore_errors=True); os.makedirs(new + "/lib"); os.makedirs(g, exist_ok=True)
    step("link", 0, 4)
    python("exports", o + "/table.c", g + "/exports.h"); python("icalls", GAME + "/GameAssembly.dll", DATA + "/il2cpp_data/Metadata/global-metadata.dat", g + "/icall_sigs.c")
    with ThreadPoolExecutor(4) as e: list(e.map(lambda n: run([ZIG, "clang", *CF, "-c", f"{g if n == 'icall_sigs' else KIT + '/runtime'}/{n}.c", "-o", f"{g}/{n}.o"]), HOST + ["icall_sigs"]))
    step("link", 1, 4)
    with open(g + "/objects", "w") as f: f.write("\n".join([f"{o}/{x}" for x in sorted(os.listdir(o)) if x.endswith(".o")] + [f"{g}/{n}.o" for n in HOST + ["icall_sigs"]]))
    run([ZIG, "ld.lld", *"-shared -m aarch64linux --strip-debug -z max-page-size=16384 -z noexecstack --build-id=none --hash-style=gnu --eh-frame-hdr -soname libil2cpp.so".split(), "-o", new + "/lib/libil2cpp.so",
         L + "/crtbegin_so.o", "@" + g + "/objects", "-L" + L, "-lm", "-ldl", "-laaudio", L + "/builtins.a", L + "/unwind.a", "-lc", L + "/builtins.a", L + "/crtend_so.o"])
    step("link", 2, 4)
    shutil.copyfile(u + "/libmain.so", new + "/lib/libmain.so"); python("patch_engine", u + "/libunity.so", new + "/lib/libunity.so")
    dex = g + "/dex"; shutil.rmtree(dex, ignore_errors=True); os.makedirs(dex)
    env = {k: v for k, v in os.environ.items() if k != "LD_LIBRARY_PATH"}
    run(["/system/bin/app_process", "-Xmx512m", "/system/bin", "com.android.tools.r8.D8", "--release", "--min-api", "30", "--output", dex, u + "/classes.jar"], env={**env, "CLASSPATH": KIT + "/d8.jar"})
    if not os.path.exists(dex + "/classes.dex"): stop("Unity's Java code could not be converted.")
    shutil.copyfile(dex + "/classes.dex", new + "/unity.dex"); shutil.copyfile(KIT + "/game.dex", new + "/game.dex"); step("link", 3, 4)
    python("game_data", DATA, u + "/unity default resources", "-", new + "/data.zip", "-", "-")
    for f in os.listdir(o):
        if f.endswith(".bin"): shutil.copyfile(f"{o}/{f}", f"{EXTERNAL}/{f}.new"); os.replace(f"{EXTERNAL}/{f}.new", f"{EXTERNAL}/{f}")
    for d, _, fs in os.walk(new):
        for f in fs: os.chmod(f"{d}/{f}", 0o555 if f.endswith(".so") else 0o444)
    with open(new + "/made.txt", "w") as f: f.write(open(KIT + "/version.txt").read())
    shutil.rmtree(RESULT, ignore_errors=True); os.rename(new, RESULT); step("link", 4, 4)


if __name__ == "__main__":
    check()
    if sys.argv[7:] == ["check"]: print("ok"); sys.exit()
    t = time.time(); os.makedirs(WORK, exist_ok=True); m = stamp(); unity(); translate(m); finish(m)
    print(f"@done 1 1\nconverted in {time.time() - t:.0f} s", flush=True)
