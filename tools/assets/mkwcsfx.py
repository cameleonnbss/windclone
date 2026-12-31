#!/usr/bin/env python3
"""Bake the WinCraft sound set into C tables.

Reads the OGG/MP3 samples in resources/games/wincraft/sounds/ (all CC0 1.0,
see resources/games/wincraft/NOTICE.md), decodes them with ffmpeg to 8-bit
unsigned mono PCM at 8 kHz and writes src/kernel/ui/games/wcsfx_data.h:
one array per sound, the wcsfx_table[] indexed like the SFX_* enum of
wincraft.c, the wcsfx_mobs[] table indexed like MOB_TYPES, and the ambience
loop (wcmusic_data[]) taken from crickets_1.mp3, 8 s with a 0.4 s crossfade
so it loops without a click.

Usage: python3 tools/assets/mkwcsfx.py [--check]
"""
import os
import shutil
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
SRC = os.path.join(ROOT, "resources", "games", "wincraft", "sounds")
DST = os.path.join(ROOT, "src", "kernel", "ui", "games", "wcsfx_data.h")
FFMPEG = "/opt/freebuff/ffmpeg/bin/ffmpeg"
if not os.path.exists(FFMPEG):
    FFMPEG = shutil.which("ffmpeg") or "ffmpeg"

RATE = 8000
# Same order as the SFX_* enum in src/kernel/ui/games/wincraft.c.
SFX = [
    ("break", "bfh1_rock_breaking_01.ogg", 900),
    ("place", "sfx100v2_hit_03.ogg", 500),
    ("hurt", "creature_hurt_01.ogg", 700),
    ("explode", "explosion.ogg", 700),
    ("craft", "item_stone_02.ogg", 500),
    ("click", "sfx100v2_switch_01.ogg", 300),
    ("mob", "creature_monster_04.ogg", 700),  # placeholder slot for SFX_MOB
    ("eat", "sfx100v2_footstep_wet_03.ogg", 450),
    ("arrow", "blade_01.ogg", 400),
    ("door_open", "door_open_01.ogg", 600),
    ("door_close", "door_close_01.ogg", 600),
    ("chest_open", "wooded_box_open.ogg", 500),
    ("chest_close", "wood_close_01.ogg", 500),
    # lot 0.1.810: break and place sounds per material (wood, stone, dirt,
    # glass, sand, metal), reusing the same CC0 banks as the footsteps.
    ("break_wood", "wood_close_01.ogg", 500),
    ("break_stone", "bfh1_rock_breaking_01.ogg", 700),
    ("break_dirt", "sfx100v2_footstep_wet_02.ogg", 400),
    ("break_glass", "bfh1_glass_hit_01.ogg", 450),
    ("break_sand", "sfx100v2_footstep_02.ogg", 400),
    ("break_metal", "item_stone_02.ogg", 500),
    ("place_wood", "sfx100v2_footstep_wood_02.ogg", 400),
    ("place_stone", "bfh1_rock_hit_01.ogg", 300),
    ("place_dirt", "sfx100v2_footstep_wet_01.ogg", 400),
    ("place_glass", "bfh1_glass_hit_01.ogg", 300),
    ("place_sand", "sfx100v2_footstep_02.ogg", 350),
    ("place_metal", "sfx100v2_switch_01.ogg", 300),
    ("step_grass", "sfx100v2_footstep_01.ogg", 400),
    ("step_stone", "bfh1_rock_hit_01.ogg", 300),
    ("step_sand", "sfx100v2_footstep_02.ogg", 400),
    ("step_gravel", "sfx100v2_stones_01.ogg", 400),
    ("step_wood", "sfx100v2_footstep_wood_01.ogg", 400),
    ("step_snow", "sfx100v2_footstep_wet_01.ogg", 400),
    ("step_wool", "sfx100v2_hit_01.ogg", 400),
    ("step_planks", "sfx100v2_footstep_wood_02.ogg", 400),
    ("step_brick", "sfx100v2_stones_03.ogg", 400),
    ("step_glass", "bfh1_glass_hit_01.ogg", 350),
    ("step_dirt", "sfx100v2_footstep_wet_02.ogg", 400),
    ("splash", "sfx100v2_footstep_wet_03.ogg", 520),  # entering water
]
# Same order as the mob types of wincraft.c (mob_sfx_names).
MOBS = [
    ("mob_creeper", "creature_monster_01.ogg", 400),
    ("mob_zombie", "creature_monster_02.ogg", 400),
    ("mob_skeleton", "creature_monster_03.ogg", 900),
    ("mob_spider", "creature_slime_01.ogg", 700),
    ("mob_cow", "creature_roar_01.ogg", 700),
    ("mob_pig", "creature_misc_01.ogg", 400),
    ("mob_chicken", "creature_misc_02.ogg", 400),
    ("mob_sheep", "creature_misc_03.ogg", 700),
    ("mob_villager", "creature_misc_04.ogg", 700),
    ("mob_blaze", "creature_monster_04.ogg", 500),   # blaze (lot 0.1.852), same CC0 bank
]
AMBIENCE = "crickets_1.mp3"
AMBIENCE_LEN = RATE * 8          # 8 s loop
AMBIENCE_FADE = RATE * 2 // 5    # 0.4 s crossfade


def decode(name, limit=None):
    cmd = [FFMPEG, "-v", "error", "-i", os.path.join(SRC, name),
           "-f", "s8", "-ac", "1", "-ar", str(RATE), "-"]
    if limit:
        cmd[-1:-1] = ["-t", "%.3f" % (limit / RATE)]
    data = subprocess.run(cmd, check=True, stdout=subprocess.PIPE).stdout
    return [b - 256 if b > 127 else b for b in data]


def clip(name, max_len):
    s = decode(name)
    peak = max(abs(v) for v in s) if s else 0
    if peak < 8:
        raise SystemExit("%s: decoded to silence" % name)
    # trim the leading and trailing silence, then clamp to max_len
    thr = max(2, peak // 40)
    a = 0
    while a < len(s) and abs(s[a]) < thr:
        a += 1
    b = len(s) - 1
    while b > a and abs(s[b]) < thr:
        b -= 1
    a = max(0, a - RATE // 200)
    b = min(len(s), b + 1)
    s = s[a:b]
    if len(s) > max_len:
        s = s[:max_len]
    peak = max(abs(v) for v in s)
    gain = 104.0 / peak
    out = [max(-128, min(127, int(round(v * gain)))) for v in s]
    fi = RATE * 3 // 1000       # 3 ms fade in
    fo = RATE * 15 // 1000      # 15 ms fade out
    for i in range(min(fi, len(out))):
        out[i] = out[i] * i // fi
    for i in range(min(fo, len(out))):
        out[-1 - i] = out[-1 - i] * i // fo
    return out + [0] * (RATE // 200)  # 5 ms tail


def ambience():
    raw = decode(AMBIENCE)
    if len(raw) < AMBIENCE_LEN + AMBIENCE_FADE:
        raise SystemExit("%s: too short for the ambience loop" % AMBIENCE)
    x = raw[:AMBIENCE_LEN + AMBIENCE_FADE]
    out = [0] * AMBIENCE_LEN
    n = AMBIENCE_LEN - AMBIENCE_FADE
    out[:n] = x[:n]
    for i in range(AMBIENCE_FADE):  # blend the tail into the samples after the loop
        t = i / AMBIENCE_FADE
        out[n + i] = int(round(x[n + i] * (1.0 - t) + x[AMBIENCE_LEN + i] * t))
    peak = max(abs(v) for v in out)
    gain = 72.0 / peak
    return [max(-128, min(127, int(round(v * gain)))) for v in out]


def emit(out, decl, data):
    out.append(decl + " = {")
    for i in range(0, len(data), 24):
        out.append("    " + ",".join(str(v) for v in data[i:i + 24]) + ",")
    out.append("};")


def main():
    lines = ["/* Generated by tools/assets/mkwcsfx.py from the CC0 1.0 samples in",
             " * resources/games/wincraft/sounds/ (see NOTICE.md). 8-bit unsigned mono",
             " * PCM at 8 kHz; a sample value v stands for the level v - 128.",
             " * Do not edit: run `python3 tools/assets/mkwcsfx.py` instead. */",
             "#ifndef WINCRAFT_WCSFX_DATA_H",
             "#define WINCRAFT_WCSFX_DATA_H",
             "",
             "#define WCSFX_RATE %d" % RATE,
             "#define WCSFX_KIND_COUNT %d" % len(SFX),
             "#define WCSFX_MOB_COUNT %d" % len(MOBS),
             "#define WCMUSIC_RATE %d" % RATE,
             "#define WCMUSIC_LEN %d" % AMBIENCE_LEN,
             ""]
    entries = []
    for kind, name, max_ms in SFX:
        data = clip(name, RATE * max_ms // 1000)
        emit(lines, "static const uint8_t wcsfx_%s[%d]" % (kind, len(data)), data)
        entries.append((kind, len(data)))
    lines.append("")
    mob_entries = []
    for kind, name, max_ms in MOBS:
        data = clip(name, RATE * max_ms // 1000)
        emit(lines, "static const uint8_t wcsfx_%s[%d]" % (kind, len(data)), data)
        mob_entries.append((kind, len(data)))
    lines.append("")
    emit(lines, "static const uint8_t wcmusic_data[WCMUSIC_LEN]", ambience())
    lines.append("")
    lines.append("struct wcsfx_entry { const uint8_t *pcm; uint16_t len; };")
    lines.append("static const struct wcsfx_entry wcsfx_table[WCSFX_KIND_COUNT] = {")
    for kind, n in entries:
        lines.append("    { wcsfx_%s, %d }," % (kind, n))
    lines.append("};")
    lines.append("static const struct wcsfx_entry wcsfx_mobs[WCSFX_MOB_COUNT] = {")
    for kind, n in mob_entries:
        lines.append("    { wcsfx_%s, %d }," % (kind, n))
    lines.append("};")
    lines.append("")
    lines.append("#endif")
    text = "\n".join(lines) + "\n"
    if "--check" in sys.argv:
        old = open(DST).read() if os.path.exists(DST) else ""
        if old != text:
            raise SystemExit("wcsfx_data.h is out of date")
        print("wcsfx_data.h: up to date (%d sfx, %d mobs, %d music samples)" %
              (len(SFX), len(MOBS), AMBIENCE_LEN))
        return
    open(DST, "w").write(text)
    print("wcsfx_data.h: %d sfx, %d mobs, %d music samples, %d bytes" %
          (len(SFX), len(MOBS), AMBIENCE_LEN, len(text)))


if __name__ == "__main__":
    main()
