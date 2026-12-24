#!/usr/bin/env python3
"""Summarise stacks.txt by thread role and function. Usage: hot.py <thin arm64 CSP binary> <stacks.txt> [top]"""
import bisect
import collections
import struct
import sys


def function_starts(path):
    data = open(path, "rb").read()
    offset, starts = 32, []
    for _ in range(struct.unpack("<I", data[16:20])[0]):
        cmd, size = struct.unpack("<II", data[offset:offset + 8])
        if cmd == 0x26:  # LC_FUNCTION_STARTS
            start, length = struct.unpack("<II", data[offset + 8:offset + 16])
            address = value = shift = 0
            for byte in data[start:start + length]:
                value |= (byte & 0x7F) << shift
                shift += 7
                if byte < 0x80:
                    address += value
                    starts.append(address)
                    value = shift = 0
        offset += size
    return starts


def main():
    starts = function_starts(sys.argv[1])
    top = int(sys.argv[3]) if len(sys.argv) > 3 else 25

    def name(frame):
        if not frame.startswith("csp:"):
            return frame
        return f"csp {0x100000000 + starts[bisect.bisect_right(starts, int(frame[4:], 16)) - 1]:x}"

    waits = ("__psynch", "mach_msg2_trap", "__semwait", "__workq", "kevent", "__ulock_wait")
    own, inclusive = collections.Counter(), collections.Counter()
    for line in open(sys.argv[2]):
        frames = [name(f) for f in line.rstrip("\n").split("\t")[2:]]
        if not frames or frames[0].startswith(waits):
            continue
        role = "dab" if "csp 102434770" in frames else "composite" if "csp 1024349fc" in frames else "main" if "csp 1000" in frames[-1] or "main" in frames[-3:] or "NSApplicationMain" in frames else "other"
        own[(role, frames[0], next((f for f in frames[1:] if f.startswith("csp")), ""))] += 1
        for f in set(frames):
            inclusive[f] += 1
    total = sum(own.values())
    print(total, "busy samples")
    for (role, leaf, caller), n in own.most_common(top):
        print(f"{100 * n / total:5.1f}%  {role:9} {leaf:40} <- {caller}")
    print("inclusive")
    for f, n in inclusive.most_common(top):
        print(f"{100 * n / total:5.1f}%  {f}")


main()
