"""Writes the il2cpp_* functions of libil2cpp.so.   python -I exports.py <table.c from genimage.py> <exports.h>"""
import re, sys
s = open(sys.argv[1]).read(); s = s[s.index("guest_exports[]"):]
special = {"il2cpp_add_internal_call": "ADD_ICALL", "il2cpp_resolve_icall": "RESOLVE_ICALL"}
special |= {n: "BY_HAND" for n in ("il2cpp_set_find_plugin_callback", "il2cpp_method_get_param_count", "il2cpp_runtime_invoke")}      # see engine_android.c
e = re.findall(r'\{ "(il2cpp_\w+)", (0x[0-9a-f]+) \}', s)
with open(sys.argv[2], "w", newline="\n") as o:
    o.writelines(f"{special.get(n, 'PLAIN')}({n}, {r})\n" for n, r in e)
print(len(e), "exports")
