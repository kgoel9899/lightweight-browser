#!/usr/bin/env python3
"""Writes WebView2Uuids.h from WebView2.h so MinGW's __uuidof works on its interfaces."""
import re, sys
src, dst = sys.argv[1], sys.argv[2]
s = open(src, encoding="utf-8", errors="replace").read()
out = ["// Generated from WebView2.h by tools/gen_uuids.py: gives MinGW the interface ids for __uuidof.\n#pragma once\n"]
seen = set()
for g, n in re.findall(r'MIDL_INTERFACE\("([0-9a-fA-F-]{36})"\)\s+(ICoreWebView2\w*)\s*:', s):
    if n in seen:
        continue
    seen.add(n)
    p = g.split("-")
    b = p[3] + p[4]
    out.append("__CRT_UUID_DECL(%s,0x%s,0x%s,0x%s,%s)\n" % (n, p[0], p[1], p[2], ",".join("0x" + b[i:i + 2] for i in range(0, 16, 2))))
open(dst, "w").writelines(out)
