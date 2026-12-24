#!/usr/bin/env python3
"""Turn symbol names in copies.json into file offsets. Usage: copy_list.py <linked bundle> <copies.json> <out.plist>"""
import json
import pathlib
import plistlib
import subprocess
import sys

binary, copies, out = sys.argv[1:]
# __TEXT starts at address 0 and file offset 0 in a bundle, so an address is also a file offset.
lines = subprocess.run(["nm", binary], check=True, capture_output=True, text=True).stdout.splitlines()
address = {name: int(value, 16) for value, _, name in (l.split() for l in lines if len(l.split()) == 3)}
rows = [{"to": address[symbol] + at, "from": source, "length": length}
        for symbol, at, source, length in json.loads(pathlib.Path(copies).read_text()) if length]
pathlib.Path(out).write_bytes(plistlib.dumps(rows, fmt=plistlib.FMT_BINARY))
