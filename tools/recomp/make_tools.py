"""Makes the tools that run on the device from their public downloads: Python as a program, Capstone, D8. See docs/BUILDING.md for the downloads.
python make_tools.py <new output folder>        Run it with a Python that has the package pefile. Result: python, libpython3.14.so, libcapstone.so, lib/, d8_android.jar"""
import glob, importlib.util, os, shutil, subprocess, sys, zipfile
OUT = sys.argv[1]; one = lambda p: glob.glob(p)[0]
CC = one("work/tools/ndk/*/toolchains/llvm/prebuilt/*/bin/clang.exe"); PY = "work/dl/python_arm/x/prefix"; CS = one("work/dl/capstone_src/x/*/")
JAVA = one("work/tools/jdk/*/bin/java.exe"); D8 = "work/tools/build-tools/android-14/lib/d8.jar"; SITE = OUT + "/lib/python3.14/site-packages/"
FLAGS = ["--target=aarch64-linux-android30", "-O2", "-Wl,-z,max-page-size=16384"]
SKIP = {"test", "idlelib", "tkinter", "turtledemo", "ensurepip", "lib2to3", "__pycache__", "pydoc_data", "site-packages", "_pyrepl", "sqlite3", "ssl.py", "asyncio", "curses", "xml", "dbm", "wsgiref", "venv", "unittest", "multiprocessing"}
MODULES = "_bisect _blake2 _csv _ctypes _heapq _json _lzma _md5 _pickle _posixsubprocess _queue _random _sha1 _sha2 _sha3 _socket _struct array binascii cmath fcntl math mmap resource select unicodedata zlib".split()
os.makedirs(SITE + "capstone/lib")
for d, ds, fs in os.walk(PY + "/lib/python3.14"):
    ds[:] = [x for x in ds if x not in SKIP and not x.startswith("config-")]
    for f in fs:
        if f in SKIP or f.endswith((".pyc", ".a")) or (f.endswith(".so") and f.split(".")[0] not in MODULES): continue
        o = f"{OUT}/lib/" + os.path.relpath(os.path.join(d, f), PY + "/lib"); os.makedirs(os.path.dirname(o), exist_ok=True); shutil.copyfile(os.path.join(d, f), o)
shutil.copyfile(PY + "/lib/libpython3.14.so", OUT + "/libpython3.14.so")
subprocess.run([CC, *FLAGS, f"-I{PY}/include/python3.14", "android/python_main.c", f"-L{PY}/lib", "-lpython3.14", "-o", OUT + "/python"], check=True)
subprocess.run([CC, *FLAGS, *"-fPIC -shared -fvisibility=hidden -w -DCAPSTONE_HAS_X86 -DCAPSTONE_USE_SYS_DYN_MEM -DCAPSTONE_SHARED".split(), f"-I{CS}src/include", *sorted(glob.glob(CS + "src/*.c")), *sorted(glob.glob(CS + "src/arch/X86/*.c")), "-o", OUT + "/libcapstone.so"], check=True)
for f in glob.glob(CS.rstrip("/\\") + "/capstone/*.py") : shutil.copyfile(f, SITE + "capstone/" + os.path.basename(f))
shutil.copyfile(OUT + "/libcapstone.so", SITE + "capstone/lib/libcapstone.so")
shutil.copyfile(importlib.util.find_spec("pefile").origin, SITE + "pefile.py"); shutil.copytree(os.path.dirname(importlib.util.find_spec("ordlookup").origin), SITE + "ordlookup", ignore=shutil.ignore_patterns("__pycache__"))
os.makedirs(OUT + "/dex"); subprocess.run([JAVA, "-Xmx3g", "-cp", D8, "com.android.tools.r8.D8", "--release", "--min-api", "30", "--lib", "work/tools/platform/android-34/android.jar", "--output", OUT + "/dex", D8], check=True, stderr=subprocess.DEVNULL)
with zipfile.ZipFile(D8) as i, zipfile.ZipFile(OUT + "/d8_android.jar", "w", zipfile.ZIP_DEFLATED) as o:
    o.write(OUT + "/dex/classes.dex", "classes.dex")
    for x in i.infolist():
        if not x.filename.endswith((".class", "/")): o.writestr(x.filename, i.read(x))
print("ready:", OUT)
