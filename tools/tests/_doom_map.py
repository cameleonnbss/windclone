#!/usr/bin/env python3
"""Map reader for the DOOM E2E test (reads the Freedoom IWAD).

The doom-test harness walks the player with real arrow keys from the port
position telemetry (doom: pos x y angle). This helper reads the real map
geometry in resources/games/freedoom1.wad so the harness does not hard-code
coordinates: it finds the level's exit switch linedef (special 11 S1 Exit
level, or 52 W1 Exit level), computes the point where the player must stand
to use it and the direction to face (the front side of the wall).

A missing exit linedef raises RuntimeError, so the test fails when the map
no longer has a usable exit switch.
"""
import math
import os
import struct

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
WAD = os.path.join(ROOT, "resources", "games", "freedoom1.wad")

EXIT_SPECIALS = {11, 52}      # S1 Exit level (switch), W1 Exit level
STAND_DIST = 40               # the use key reaches lines within 64 units


class DoomMap:
    def __init__(self, mapname, wad=WAD):
        with open(wad, "rb") as fh:
            data = fh.read()
        ident, count, diroff = struct.unpack("<4sii", data[:12])
        if ident != b"IWAD":
            raise RuntimeError("%s is not an IWAD" % wad)
        lumps = []
        for i in range(count):
            off, size, name = struct.unpack("<ii8s", data[diroff + i * 16:diroff + i * 16 + 16])
            lumps.append((name.rstrip(b"\0").decode("ascii", "replace"), off, size))
        try:
            start = [k for k, x in enumerate(lumps) if x[0] == mapname][0]
        except IndexError:
            raise RuntimeError("map %s not found in %s" % (mapname, wad))
        raw = {}
        j = start + 1
        while j < len(lumps) and not (len(lumps[j][0]) >= 4 and lumps[j][0][0] == "E" and lumps[j][0][2] == "M"):
            name, off, size = lumps[j]
            raw[name] = data[off:off + size]
            j += 1

        vb = raw["VERTEXES"]
        self.verts = [struct.unpack("<hh", vb[k * 4:k * 4 + 4]) for k in range(len(vb) // 4)]
        lb = raw["LINEDEFS"]
        self.lines = [struct.unpack("<HHHHHHH", lb[k * 14:k * 14 + 14]) for k in range(len(lb) // 14)]
        tb = raw["THINGS"]
        self.things = [struct.unpack("<hhHHH", tb[k * 10:k * 10 + 10]) for k in range(len(tb) // 10)]

    def exit_switch(self, mapname=None):
        """(linedef index, stand x, stand y, facing degrees) of the exit
        switch: the player stands STAND_DIST units in front of the middle
        of the wall and looks at it (0 east, 90 north, 180 west, 270 south)."""
        for k, ll in enumerate(self.lines):
            if ll[3] not in EXIT_SPECIALS:
                continue
            x1, y1 = self.verts[ll[0]]
            x2, y2 = self.verts[ll[1]]
            mx, my = (x1 + x2) / 2.0, (y1 + y2) / 2.0
            dx, dy = x2 - x1, y2 - y1
            length = math.hypot(dx, dy) or 1.0
            # side 0 is the front side, on the right of the line direction
            nx, ny = dy / length, -dx / length
            sx = int(round(mx + nx * STAND_DIST))
            sy = int(round(my + ny * STAND_DIST))
            face = int(round(math.degrees(math.atan2(-ny, -nx)))) % 360
            return (k, sx, sy, face)
        raise RuntimeError("%s has no exit linedef (special 11/52)" % (mapname or "map"))

    def items(self, kinds):
        """Map things of the given type ids as [(x, y, type), ...]."""
        return [(t[0], t[1], t[3]) for t in self.things if t[3] in kinds]


if __name__ == "__main__":
    m = DoomMap("E1M2")
    k, sx, sy, face = m.exit_switch("E1M2")
    print("E1M2 exit switch: linedef %d, stand (%d, %d), face %d deg" % (k, sx, sy, face))
    print("keys:", m.items({5, 6, 13, 38, 39, 40}))
