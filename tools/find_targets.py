#!/usr/bin/env python3
"""Find the code and data named in one CSP build in another build.

Usage: find_targets.py <known CSP> <its file in targets/> <other CSP>

Code is compared without the parts that hold addresses. "same" means that the machine code is otherwise identical, field
offsets included; anything else needs a look before it may be used.
"""
import collections
import difflib
import pathlib
import struct
import sys
import uuid

import numpy as np

BASE = 0x100000000


def arm64_slice(data):
    magic, count = struct.unpack(">II", data[:8])
    if magic != 0xCAFEBABE:
        return data
    for i in range(count):
        cpu, _, offset, size, _ = struct.unpack(">5I", data[8 + 20 * i:28 + 20 * i])
        if cpu == 0x0100000C:
            return data[offset:offset + size]
    sys.exit("no arm64 code")


class Image:
    def __init__(self, path):
        self.data = data = arm64_slice(pathlib.Path(path).read_bytes())
        self.segments, starts, at = [], None, 32
        for _ in range(struct.unpack("<I", data[16:20])[0]):
            cmd, size = struct.unpack("<II", data[at:at + 8])
            if cmd == 0x19:
                name = data[at + 8:at + 24].rstrip(b"\0").decode()
                address, length, offset, stored = struct.unpack("<4Q", data[at + 24:at + 56])
                self.segments.append((name, address, length, offset, stored))
                for s in range(struct.unpack("<I", data[at + 64:at + 68])[0]):
                    section = at + 72 + 80 * s
                    if data[section:section + 16].rstrip(b"\0") == b"__text" and name == "__TEXT":
                        self.text, self.size = struct.unpack("<2Q", data[section + 32:section + 48])
            elif cmd == 0x26:
                starts = struct.unpack("<II", data[at + 8:at + 16])
            elif cmd == 0x1B:
                self.uuid = str(uuid.UUID(bytes=data[at + 8:at + 24])).upper()
            at += size
        self.words = np.frombuffer(data, "<u4", self.size // 4, self.text - BASE)
        self.starts = self._starts(*starts)
        self.plain = self._plain()
        self.index = {int(a): i for i, a in enumerate(self.starts)}

    def _starts(self, offset, size):
        out, address, value, shift = [], BASE, 0, 0
        for byte in self.data[offset:offset + size]:
            value |= (byte & 0x7F) << shift
            shift += 7
            if byte & 0x80:
                continue
            if not value:
                break
            address += value
            if self.text <= address < self.text + self.size:
                out.append(address)
            value = shift = 0
        return np.array(out, np.int64)

    def _plain(self):
        w = self.words
        out = w.copy()
        page = w & 0x9F000000 == 0x90000000
        out[page] &= 0x9F00001F
        near = w & 0x9F000000 == 0x10000000
        out[near] &= 0x9F00001F
        calls = w & 0x7C000000 == 0x14000000
        out[calls] &= 0xFC000000
        low = (w & 0x7F800000 == 0x11000000) | (w & 0x3B000000 == 0x39000000)  # add, and loads and stores, with an offset
        base = w >> 5 & 31
        for k in range(1, 13):
            hit = np.zeros(len(w), bool)
            hit[k:] = low[k:] & page[:-k] & (base[k:] == w[:-k] & 31)
            out[hit] &= 0xFFC003FF
        return out

    def function(self, address):
        """Start and end of the function that holds the address, as word numbers."""
        i = int(np.searchsorted(self.starts, address, "right")) - 1
        end = self.starts[i + 1] if i + 1 < len(self.starts) else self.text + self.size
        return (int(self.starts[i]) - self.text) // 4, (int(end) - self.text) // 4

    def code(self, address):
        a, b = self.function(address)
        return self.plain[a:b].tobytes()

    def in_text(self, address):
        return self.text <= address < self.text + self.size

    def references(self, start, end):
        """(word number, address) of every call and every full address made in a function."""
        pages = {}
        for i in range(start, end):
            w, pc = int(self.words[i]), self.text + 4 * i
            if w & 0x7C000000 == 0x14000000:
                delta = (w & 0x3FFFFFF) - ((w & 0x2000000) << 1)
                yield i, pc + 4 * delta
            elif w & 0x9F000000 == 0x90000000:
                delta = (w >> 5 & 0x7FFFF) << 2 | w >> 29 & 3
                delta -= (delta & 0x100000) << 1
                pages[w & 31] = (pc & ~0xFFF) + (delta << 12), i
            elif int(self.words[i]) != int(self.plain[i]) and (w >> 5 & 31) in pages and i - pages[w >> 5 & 31][1] <= 12:
                offset = w >> 10 & 0xFFF
                if w & 0x7F800000 != 0x11000000:
                    vector = w >> 26 & 1 and w >> 23 & 1
                    offset <<= 4 if vector else w >> 30
                yield i, pages[w >> 5 & 31][0] + offset


class Finder:
    def __init__(self, old, new):
        self.old, self.new = old, new
        table = collections.defaultdict(list)
        for a in new.starts:
            table[new.code(int(a))].append(int(a))
        self.by_code = table
        self.votes = collections.defaultdict(collections.Counter)
        self.seen = set()

    def learn(self):
        """Every function that is unique and unchanged tells where the things it refers to have gone."""
        old, new = self.old, self.new
        mine = collections.Counter(old.code(int(a)) for a in old.starts)
        self.anchors = {}
        for a in map(int, old.starts):
            code = old.code(a)
            if mine[code] == 1 and len(self.by_code.get(code, ())) == 1:
                self.anchors[a] = self.by_code[code][0]

    def vote(self, wanted):
        old, new = self.old, self.new
        for a, b in self.anchors.items():
            s, e = old.function(a)
            for (i, x), (j, y) in zip(old.references(s, e), new.references(*new.function(b))):
                if x in wanted:
                    self.votes[x][y] += 1

    def find(self, address):
        old, new = self.old, self.new
        votes = self.votes[address].most_common(3)
        if not old.in_text(address) or address not in old.index:
            if old.in_text(address):  # inside a function
                start = old.text + 4 * old.function(address)[0]
                if start in self.anchors:
                    return "same", self.anchors[start] + address - start, "inside"
            return ("by use" if votes else "missing"), votes[0][0] if votes else 0, votes
        code = old.code(address)
        if address in self.anchors:
            return "same", self.anchors[address], votes[:1]
        twins = self.by_code.get(code, [])
        for y, n in votes:
            if y in twins:
                return "same", y, f"{len(twins)} twins, {n} uses"
        if votes and new.in_text(votes[0][0]):
            y = votes[0][0]
            return "changed", y, f"{self.alike(address, y):.3f} alike, uses {votes}"
        lo, hi = self.between(address)
        near = [int(b) for b in new.starts[lo:hi]]
        best = max(((self.alike(address, b), b) for b in near if .5 < len(new.code(b)) / len(code) < 2), default=(0, 0))
        return ("changed" if best[0] > .6 else "missing"), best[1], f"{best[0]:.3f} alike, by place, {len(twins)} twins"

    def between(self, address):
        """The functions that lie between the nearest unchanged neighbours."""
        old, new, i = self.old, self.new, self.old.index[address]
        def look(step):
            j = i + step
            while 0 <= j < len(old.starts):
                hit = self.anchors.get(int(old.starts[j]))
                if hit:
                    return new.index[hit]
                j += step
        lo, hi = look(-1) or 0, look(1) or len(new.starts)
        return (lo, hi) if 0 < hi - lo < 400 else (max(0, lo - 60), lo + 60)

    def alike(self, address, other):
        a = np.frombuffer(self.old.code(address), "<u4").tolist()
        b = np.frombuffer(self.new.code(other), "<u4").tolist()
        return difflib.SequenceMatcher(None, a, b, autojunk=False).ratio() if len(a) * len(b) < 4e7 else 0


def main():
    old, new = Image(sys.argv[1]), Image(sys.argv[3])
    rows = [l.split() for l in pathlib.Path(sys.argv[2]).read_text().splitlines() if l.strip() and l[0] != "#"]
    wanted = {r[-2]: int(r[-1], 16) for r in rows if r[0] not in ("version", "uuid", "slots", "unproven", "layout", "without")}
    finder = Finder(old, new)
    finder.learn()
    finder.vote(set(wanted.values()))
    print(f"uuid {new.uuid}  {len(old.starts)} functions, {len(new.starts)} here, {len(finder.anchors)} unchanged and unique")
    for name, address in wanted.items():
        how, where, note = finder.find(address)
        print(f"{name:22} {address:#x} {where:#x} {how:8} {note}")


if __name__ == "__main__":
    main()
