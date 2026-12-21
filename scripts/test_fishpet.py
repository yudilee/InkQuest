#!/usr/bin/env python3
"""Simulator regression checks for the Virtual Aquarium.

Covers the fresh-tank species chooser, tool XP/cooldown, FSH2 -> FSH3 legacy
migration (including the old Egg/Fry chooser), and rendering at every growth
stage with ranks 1-8 community groups (Neon Tetra school, Corydoras school,
solo Betta). It also verifies rank 6-8 unlock saves and high-rank sleep screens.
Unlike the old 28-byte save the current format is self-describing (FSH3) and
never transforms one species into another.
"""

from __future__ import annotations

import argparse
import os
import re
import struct
import subprocess
import sys
import tempfile
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
DEFAULT_PROGRAM = ROOT / ".pio" / "build" / "simulator" / "program"

MAGIC2 = b"FSH2"
MAGIC3 = b"FSH3"
MAGIC4 = b"FSH4"
STATE_SIZE4 = 72
STATE_SIZE3 = 64
STATE_SIZE2 = 28
SPECIES = ["Goldfish", "Guppy", "Betta", "Molly", "Pufferfish", "Catfish", "Neon Tetra", "Corydoras"]
GROWTH = ["Egg", "Fry", "Juvenile", "Adult", "Elder"]

ENTER_SCRIPT = "1200:DOWN;1500:DOWN;1800:ENTER;2600:ENTER;3400:ENTER;3900:ENTER;5000:BACK;6000:QUIT"
NO_SAVE_SCRIPT = "1200:DOWN;1500:DOWN;1800:ENTER;2400:BACK;3400:QUIT"
MIGRATE_SCRIPT = "1200:DOWN;1500:DOWN;1800:ENTER;3000:BACK;4000:QUIT"
CHOOSER_SCRIPT = "1200:DOWN;1500:DOWN;1800:ENTER;2500:DOWN;2700:DOWN;2900:ENTER;4000:BACK;5000:QUIT"
RENDER_SCRIPT = "1200:DOWN;1500:DOWN;1800:ENTER;3000:BACK;4000:QUIT"
START_FRESH_SCRIPT = "1200:DOWN;1500:DOWN;1800:ENTER;2400:LEFT;2800:ENTER;3300:DOWN;3700:ENTER;4700:BACK;5700:QUIT"
START_FRESH_PICK_SCRIPT = ("1200:DOWN;1500:DOWN;1800:ENTER;2400:LEFT;2800:ENTER;3300:DOWN;3700:ENTER;"
                           "4700:DOWN;5000:ENTER;5800:BACK;6800:QUIT")
START_FRESH_CANCEL_SCRIPT = "1200:DOWN;1500:DOWN;1800:ENTER;2400:LEFT;2800:ENTER;3300:BACK;4300:BACK;5300:QUIT"


def build_fsh2(stage, hunger, algae, happy, sick, waste, sleep_mode, age, care, last_saved):
    buf = bytearray(STATE_SIZE2)
    buf[0:4] = MAGIC2
    buf[4] = stage
    buf[5] = hunger
    buf[6] = algae
    buf[7] = happy
    buf[8] = sick
    buf[9] = waste
    buf[10] = sleep_mode
    buf[11] = 0  # old animation frame; ignored by FSH3
    struct.pack_into("<I", buf, 12, age)
    struct.pack_into("<I", buf, 16, care)
    struct.pack_into("<Q", buf, 20, last_saved)
    return bytes(buf)


def build_fsh3(species, growth, seen_growth, seen_rank, hunger, algae, happy, sick, waste, sleep_mode,
               feed_tally, tool_xp_today, age, care, last_saved, tool_xp_day=0, tool_last_xp=None,
               egg_count=0, bonus_tankmates=0, last_books_count=0, egg_flags=0):
    if tool_last_xp is None:
        tool_last_xp = [0, 0, 0, 0, 0]
    buf = bytearray(STATE_SIZE3)
    buf[0:4] = MAGIC3
    buf[4] = species
    buf[5] = growth
    buf[6] = hunger
    buf[7] = algae
    buf[8] = happy
    buf[9] = sick
    buf[10] = waste
    buf[11] = sleep_mode
    buf[12] = feed_tally
    buf[13] = tool_xp_today
    buf[14] = seen_growth
    buf[15] = seen_rank
    struct.pack_into("<I", buf, 16, age)
    struct.pack_into("<I", buf, 20, care)
    struct.pack_into("<Q", buf, 24, last_saved)
    struct.pack_into("<I", buf, 32, tool_xp_day)
    for i, value in enumerate(tool_last_xp):
        struct.pack_into("<I", buf, 36 + i * 4, value)
    struct.pack_into("<I", buf, 56, last_books_count)
    buf[60] = egg_count
    buf[61] = bonus_tankmates
    buf[62] = egg_flags
    return bytes(buf)


def build_global_stats(completed_books: int) -> bytes:
    """A legacy 175-byte v4 global stats payload; the loader accepts it without a trailer."""
    buf = bytearray(175)
    buf[0] = 4
    struct.pack_into("<I", buf, 13, completed_books)
    return bytes(buf)


def parse_fsh3(data: bytes) -> dict:
    if len(data) == STATE_SIZE4 and data[:4] == MAGIC4:
        badges = struct.unpack_from("<H", data, 64)[0]
        rares = struct.unpack_from("<H", data, 66)[0]
        special_eggs = data[68]
    elif len(data) == STATE_SIZE3 and data[:4] == MAGIC3:
        badges = 0
        rares = 0
        special_eggs = 0
    else:
        raise AssertionError(f"expected {STATE_SIZE4}-byte FSH4 or {STATE_SIZE3}-byte FSH3, got {len(data)} bytes {data[:4]!r}")
    return {
        "species": data[4],
        "growth": data[5],
        "hunger": data[6],
        "algae": data[7],
        "happy": data[8],
        "sick": data[9],
        "waste": data[10],
        "sleep_mode": data[11],
        "feed_tally": data[12],
        "tool_xp_today": data[13],
        "seen_growth": data[14],
        "seen_rank": data[15],
        "age": struct.unpack_from("<I", data, 16)[0],
        "care": struct.unpack_from("<I", data, 20)[0],
        "last_saved": struct.unpack_from("<Q", data, 24)[0],
        "tool_xp_day": struct.unpack_from("<I", data, 32)[0],
        "tool_last_xp": [struct.unpack_from("<I", data, 36 + i * 4)[0] for i in range(5)],
        "last_books_count": struct.unpack_from("<I", data, 56)[0],
        "egg_count": data[60],
        "bonus_tankmates": data[61],
        "egg_flags": data[62],
        "unlocked_badges": badges,
        "rare_unlocks": rares,
        "special_egg_count": special_eggs,
    }


def runtime_env(program: Path) -> dict:
    env = os.environ.copy()
    for key in list(env):
        if key.startswith(("CROSSINK_SIMULATOR_SMOKE", "CROSSPOINT_SIM_INPUT_SCRIPT",
                           "CROSSPOINT_SIM_SCREENSHOTS")):
            env.pop(key)
    env["SDL_VIDEODRIVER"] = "dummy"
    env["SDL_AUDIODRIVER"] = "dummy"
    wolfssl = Path.home() / ".local" / "wolfssl" / "usr" / "lib" / "x86_64-linux-gnu"
    if wolfssl.is_dir():
        existing = env.get("LD_LIBRARY_PATH")
        env["LD_LIBRARY_PATH"] = str(wolfssl) + (":" + existing if existing else "")
    return env


def run_case(program: Path, script: str, seeded_save: bytes | None = None, timeout: float = 25.0,
             after_wake: str | None = None, extra_files: dict[str, bytes] | None = None):
    with tempfile.TemporaryDirectory(prefix="fishpet-sim-") as tmp:
        root = Path(tmp)
        fs = root / "fs_"
        crosspoint = fs / ".crosspoint"
        crosspoint.mkdir(parents=True)
        if seeded_save is not None:
            (crosspoint / "fishpet.dat").write_bytes(seeded_save)
        for relative, content in (extra_files or {}).items():
            target = fs / relative.lstrip("/")
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(content)
        env = runtime_env(program)
        env["CROSSPOINT_SIM_INPUT_SCRIPT"] = script
        if after_wake is not None:
            env["CROSSPOINT_SIM_INPUT_SCRIPT_AFTER_WAKE"] = after_wake
        proc = subprocess.run(
            [str(program)],
            cwd=root,
            env=env,
            text=True,
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
            timeout=timeout,
        )
        save_path = crosspoint / "fishpet.dat"
        save = save_path.read_bytes() if save_path.exists() else None
        return proc, save


def require_success(proc, label: str):
    if proc.returncode != 0:
        raise AssertionError(f"{label}: simulator exit {proc.returncode}\n{proc.stdout[-3000:]}")
    if re.search(r"Segmentation fault|Assertion failed|std::bad_alloc|uncaught exception", proc.stdout):
        raise AssertionError(f"{label}: simulator crashed\n{proc.stdout[-3000:]}")


def case_fresh_tank(program: Path):
    proc, save = run_case(program, ENTER_SCRIPT)
    require_success(proc, "fresh tank")
    if save is None:
        raise AssertionError("fresh tank did not write a save")
    st = parse_fsh3(save)
    assert st["species"] == 0, st
    assert st["growth"] == 0, st
    assert st["seen_growth"] == 0 and st["seen_rank"] == 1, st
    assert st["sleep_mode"] == 0, st
    assert st["hunger"] == 100, st  # Feed once; second Feed should be rejected as full.
    assert st["happy"] == 90, st
    assert st["care"] == 1, st
    assert st["feed_tally"] == 1, st
    assert st["tool_xp_today"] == 1, st
    assert st["tool_last_xp"][0] > 0, st
    assert st["last_saved"] > 0, st
    print("  fresh tank: species chooser, feed, full-feed rejection, cooldown and save OK")


def case_no_species_no_save(program: Path):
    proc, save = run_case(program, NO_SAVE_SCRIPT)
    require_success(proc, "exit chooser without choosing")
    if save is not None:
        raise AssertionError("exiting a fresh chooser without choosing wrote fishpet.dat")
    print("  fresh chooser: exit without choosing creates no save OK")


def case_legacy_migration(program: Path):
    now = int(time.time())
    save = build_fsh2(stage=3, hunger=50, algae=20, happy=60, sick=0, waste=1, sleep_mode=3,
                      age=100, care=70, last_saved=now)
    proc, out = run_case(program, MIGRATE_SCRIPT, seeded_save=save)
    require_success(proc, "legacy migration")
    if out is None:
        raise AssertionError("legacy FSH2 save was not migrated")
    st = parse_fsh3(out)
    assert st["species"] == 1, st  # old stage 3 = Guppy
    assert st["growth"] == 3, st   # care 70 = Adult
    assert st["seen_growth"] == 3 and st["seen_rank"] == 3, st
    assert st["sleep_mode"] == 2, st  # old 30m interval becomes 30m
    assert st["care"] == 70, st
    assert st["hunger"] == 50 and st["happy"] == 60 and st["algae"] == 20 and st["waste"] == 1, st
    assert st["age"] in (100, 101), st
    print("  legacy FSH2: Guppy/Adult migration, seen state and 30m sleep mode OK")


def case_legacy_chooser(program: Path):
    now = int(time.time())
    save = build_fsh2(stage=1, hunger=80, algae=12, happy=85, sick=0, waste=0, sleep_mode=1,
                      age=10, care=0, last_saved=now)
    proc, out = run_case(program, CHOOSER_SCRIPT, seeded_save=save)
    require_success(proc, "legacy Egg/Fry chooser")
    if out is None:
        raise AssertionError("legacy Egg/Fry save was not written after species choice")
    st = parse_fsh3(out)
    assert st["species"] == 2, st  # Betta selected from the chooser.
    assert st["growth"] == 1, st   # Old Fry stays a fry (age fallback).
    assert st["seen_growth"] == 1 and st["seen_rank"] == 1, st
    assert st["sleep_mode"] == 1, st  # Old static sleep screen preserved.
    assert st["age"] in (10, 11), st
    assert st["care"] == 0, st
    print("  legacy Egg/Fry: chooser selects Betta without species morph and preserves state OK")


def case_render_matrix(program: Path):
    now = int(time.time())
    # (species, growth, care, label): covers every main species and every
    # growth stage; care also unlocks every tankmate rank through rank 5.
    matrix = [
        (0, 0, 0, "Goldfish/Egg"),
        (1, 1, 5, "Guppy/Fry"),
        (2, 2, 25, "Betta/Juvenile"),
        (3, 3, 65, "Molly/Adult"),
        (3, 4, 120, "Molly/Elder rank 4"),
        (0, 4, 200, "Goldfish/Elder rank 5"),
        (0, 4, 240, "Goldfish/Elder rank 6 Neon school"),
        (1, 4, 320, "Guppy/Elder rank 7 Corydoras school"),
        (2, 4, 420, "Betta/Elder rank 8 - no second Betta"),
        (0, 4, 420, "Goldfish/Elder rank 8 Betta + cave"),
    ]
    for species, growth, care, label in matrix:
        rank = (1 if care < 25 else 2 if care < 65 else 3 if care < 120 else 4 if care < 200 else 5 if care < 240
                else 6 if care < 320 else 7 if care < 420 else 8)
        save = build_fsh3(species=species, growth=growth, seen_growth=growth, seen_rank=rank,
                          hunger=80, algae=12, happy=85, sick=0, waste=0, sleep_mode=0,
                          feed_tally=0, tool_xp_today=0, age=0, care=care, last_saved=now)
        proc, out = run_case(program, RENDER_SCRIPT, seeded_save=save)
        require_success(proc, f"render {label}")
        if out is None:
            raise AssertionError(f"render {label}: save disappeared")
        st = parse_fsh3(out)
        if st["species"] != species or st["growth"] != growth:
            raise AssertionError(f"render {label}: state changed to {st}")
    print("  render matrix: all main species, Egg..Elder, and ranks 1-8 community groups OK")


def case_rank_unlock_announcements(program: Path):
    now = int(time.time())
    cases = [
        (0, 240, 5, 6, "Goldfish rank 5 -> 6 Neon Tetra school"),
        (0, 320, 6, 7, "Goldfish rank 6 -> 7 Corydoras school"),
        (2, 420, 7, 8, "Betta rank 7 -> 8 kept solitary"),
        (0, 420, 7, 8, "Goldfish rank 7 -> 8 Betta + slate cave"),
    ]
    for species, care, seen_rank, expected_rank, label in cases:
        save = build_fsh3(species=species, growth=4, seen_growth=4, seen_rank=seen_rank,
                          hunger=80, algae=12, happy=85, sick=0, waste=0, sleep_mode=0,
                          feed_tally=0, tool_xp_today=0, age=0, care=care, last_saved=now)
        proc, out = run_case(program, RENDER_SCRIPT, seeded_save=save)
        require_success(proc, f"rank unlock {label}")
        if out is None:
            raise AssertionError(f"rank unlock {label}: save disappeared")
        st = parse_fsh3(out)
        if st["seen_rank"] != expected_rank or st["species"] != species:
            raise AssertionError(f"rank unlock {label}: expected seen_rank {expected_rank}, got {st}")
    print("  rank unlock announcements: ranks 6-8 detected, saved, and rendered without changing species")


def case_sleep_screen(program: Path):
    now = int(time.time())
    sleep_cases = [
        (1, 65, 3, "Static rank 3"),
        (2, 65, 3, "30m live rank 3"),
        (1, 320, 7, "Static rank 7 with new plants"),
        (2, 420, 8, "30m live rank 8 with new community"),
    ]
    for sleep_mode, care, seen_rank, label in sleep_cases:
        save = build_fsh3(species=0, growth=4 if care >= 120 else 3, seen_growth=4 if care >= 120 else 3,
                          seen_rank=seen_rank, hunger=80, algae=12, happy=85, sick=0, waste=0,
                          sleep_mode=sleep_mode, feed_tally=0, tool_xp_today=0, age=10, care=care, last_saved=now)
        proc, out = run_case(program, "900:SLEEP;3500:ENTER", seeded_save=save, after_wake="2200:QUIT")
        require_success(proc, f"sleep screen {label}")
        if "Entering activity: Sleep" not in proc.stdout:
            raise AssertionError(f"sleep screen {label}: Sleep activity was not entered\n{proc.stdout[-2000:]}")
        if out != save:
            raise AssertionError(f"sleep screen {label}: timer/sleep rendering wrote fishpet.dat")
    print("  sleep screen: Static and 30m live at ranks 3/7/8 render without writing state OK")


def case_start_fresh(program: Path):
    now = int(time.time())
    save = build_fsh3(species=3, growth=4, seen_growth=4, seen_rank=5, hunger=80, algae=12, happy=85,
                      sick=0, waste=0, sleep_mode=2, feed_tally=0, tool_xp_today=0, age=10, care=200,
                      last_saved=now, egg_count=1, bonus_tankmates=1 << 1, egg_flags=3)

    proc, out = run_case(program, START_FRESH_CANCEL_SCRIPT, seeded_save=save)
    require_success(proc, "start fresh cancel")
    if out is None:
        raise AssertionError("cancelling Start Fresh erased the save")
    st = parse_fsh3(out)
    assert st["species"] == 3 and st["care"] == 200 and st["sleep_mode"] == 2, st
    assert st["egg_count"] == 1 and st["bonus_tankmates"] == (1 << 1) and st["egg_flags"] == 3, st

    proc, out = run_case(program, START_FRESH_SCRIPT, seeded_save=save)
    require_success(proc, "start fresh erase")
    if out is not None:
        raise AssertionError("Start Fresh did not erase the old save by exiting the chooser")

    proc, out = run_case(program, START_FRESH_PICK_SCRIPT, seeded_save=save)
    require_success(proc, "start fresh pick")
    if out is None:
        raise AssertionError("Start Fresh chooser did not write a new save")
    st = parse_fsh3(out)
    assert st["species"] == 1, st
    assert st["growth"] == 0, st
    assert st["seen_growth"] == 0 and st["seen_rank"] == 1, st
    assert st["care"] == 0 and st["age"] == 0, st
    assert st["sleep_mode"] == 0, st
    assert st["hunger"] == 80 and st["algae"] == 12 and st["happy"] == 85, st
    assert st["feed_tally"] == 0 and st["tool_xp_today"] == 0, st
    assert st["egg_count"] == 0 and st["bonus_tankmates"] == 0 and st["egg_flags"] == 3, st
    print("  start fresh: cancel keeps state; confirm erases and allows a new fish with reset progress OK")


def case_mystery_eggs(program: Path):
    now = int(time.time())
    base = build_fsh3(species=0, growth=4, seen_growth=4, seen_rank=8, hunger=80, algae=12, happy=85,
                      sick=0, waste=0, sleep_mode=0, feed_tally=0, tool_xp_today=0, age=20, care=420,
                      last_saved=now)

    # Reading backfill: 7 completed books at 3 per egg gives the capped 2 eggs.
    stats_script = "1000:DOWN;1200:DOWN;1400:DOWN;1600:ENTER;2800:BACK;3800:QUIT"
    proc, out = run_case(program, stats_script, seeded_save=base,
                         extra_files={".crosspoint/global_stats_crossink-simulator.bin": build_global_stats(7)})
    require_success(proc, "reading egg backfill")
    if out is None:
        raise AssertionError("reading egg backfill did not save")
    st = parse_fsh3(out)
    assert st["egg_count"] == 2, st
    assert st["egg_flags"] == 1 and st["last_books_count"] == 7, st
    assert st["bonus_tankmates"] == 0, st

    # Opening a seeded egg hatches one unlocked, non-Betta bonus tankmate.
    seeded = build_fsh3(species=0, growth=4, seen_growth=4, seen_rank=8, hunger=80, algae=12, happy=85,
                        sick=0, waste=0, sleep_mode=0, feed_tally=0, tool_xp_today=0, age=20, care=420,
                        last_saved=now, egg_count=1, egg_flags=1)
    hatch_script = "1200:DOWN;1500:DOWN;1800:ENTER;2400:LEFT;2700:LEFT;3000:ENTER;6000:BACK;7000:QUIT"
    proc, out = run_case(program, hatch_script, seeded_save=seeded)
    require_success(proc, "mystery egg hatch")
    if out is None:
        raise AssertionError("mystery egg hatch did not save")
    st = parse_fsh3(out)
    assert st["egg_count"] == 0, st
    assert st["egg_flags"] == 1, st
    assert st["bonus_tankmates"] != 0, st
    assert (st["bonus_tankmates"] & ~0xFA) == 0, st  # only unlocked non-Betta species bits

    # With no unlocked tankmate yet, the egg is preserved and can be opened later.
    low = build_fsh3(species=0, growth=0, seen_growth=0, seen_rank=1, hunger=80, algae=12, happy=85,
                     sick=0, waste=0, sleep_mode=0, feed_tally=0, tool_xp_today=0, age=0, care=0,
                     last_saved=now, egg_count=1, egg_flags=1)
    proc, out = run_case(program, hatch_script, seeded_save=low)
    require_success(proc, "mystery egg waits for rank")
    if out is None:
        raise AssertionError("low-rank egg check did not save")
    st = parse_fsh3(out)
    assert st["egg_count"] == 1 and st["bonus_tankmates"] == 0, st

    print("  mystery eggs: reading backfill, random hatch and low-rank waiting OK")


def case_egg_cadence(program: Path):
    now = int(time.time())
    base = build_fsh3(species=0, growth=4, seen_growth=4, seen_rank=8, hunger=80, algae=12, happy=85,
                      sick=0, waste=0, sleep_mode=0, feed_tally=0, tool_xp_today=0, age=20, care=420,
                      last_saved=now, egg_flags=1)

    # Hold Confirm opens the Tank Menu; Down selects "every 5 books"; Confirm saves.
    menu_script = "1200:DOWN;1500:DOWN;1800:ENTER;2300:ENTER:900;3800:DOWN;4100:ENTER;5200:BACK;6200:QUIT"
    proc, out = run_case(program, menu_script, seeded_save=base)
    require_success(proc, "tank menu cadence")
    if out is None:
        raise AssertionError("tank menu cadence did not save")
    st = parse_fsh3(out)
    assert st["egg_flags"] == 3, st  # initialized + cadence index 1 (5 books)

    # Five-book cadence awards two eggs for ten completed books.
    stats_script = "1000:DOWN;1200:DOWN;1400:DOWN;1600:ENTER;2800:BACK;3800:QUIT"
    five = build_fsh3(species=0, growth=4, seen_growth=4, seen_rank=8, hunger=80, algae=12, happy=85,
                      sick=0, waste=0, sleep_mode=0, feed_tally=0, tool_xp_today=0, age=20, care=420,
                      last_saved=now, egg_flags=3)
    proc, out = run_case(program, stats_script, seeded_save=five,
                         extra_files={".crosspoint/global_stats_crossink-simulator.bin": build_global_stats(10)})
    require_success(proc, "five-book cadence backfill")
    if out is None:
        raise AssertionError("five-book cadence backfill did not save")
    st = parse_fsh3(out)
    assert st["egg_count"] == 2 and st["last_books_count"] == 10, st
    assert st["egg_flags"] == 3, st

    print("  egg cadence: Tank Menu changes to 5 books and 5-book milestones award correctly OK")


def build_fsh4(species=0, growth=4, seen_growth=4, seen_rank=8, hunger=80, algae=12, happy=85,
               sick=0, waste=0, sleep_mode=0, feed_tally=0, tool_xp_today=0, age=20, care=420,
               last_saved=0, egg_count=0, bonus_tankmates=0, last_books_count=0, egg_flags=1,
               unlocked_badges=0, rare_unlocks=0, special_egg_count=0, rare_hidden=0, tank_style=0):
    buf = bytearray(build_fsh3(species, growth, seen_growth, seen_rank, hunger, algae, happy,
                               sick, waste, sleep_mode, feed_tally, tool_xp_today, age, care,
                               last_saved, egg_count=egg_count, bonus_tankmates=bonus_tankmates,
                               last_books_count=last_books_count, egg_flags=egg_flags))
    buf.extend(b"\x00" * (STATE_SIZE4 - STATE_SIZE3))
    buf[0:4] = MAGIC4
    struct.pack_into("<HHBHB", buf, 64, unlocked_badges, rare_unlocks, special_egg_count,
                     rare_hidden, tank_style)
    return bytes(buf)


def case_badges_and_rares(program: Path):
    now = int(time.time())
    # 1. Completed books = 5 unlocks badges 0 ("First Finish", 2 bks) and 3 ("Book Club", 5 bks) -> 2 special eggs.
    base = build_fsh4(last_saved=now)
    enter_script = "1000:DOWN;1200:DOWN;1400:DOWN;1600:ENTER;3200:BACK;4200:QUIT"
    proc, out = run_case(program, enter_script, seeded_save=base,
                         extra_files={".crosspoint/global_stats_crossink-simulator.bin": build_global_stats(5)})
    require_success(proc, "badges unlock")
    assert out is not None and len(out) == STATE_SIZE4 and out[:4] == MAGIC4
    badges, rares, special_eggs, hidden, style = struct.unpack_from("<HHBHB", out, 64)
    assert badges == ((1 << 0) | (1 << 3)), f"expected badges 0x9, got {badges:#x}"
    assert special_eggs == 2 and rares == 0 and hidden == 0 and style == 0

    # 2. Open one Special Blind-Box Egg via Tank Menu index 5 -> 1 rare unlocked, 1 egg left.
    open_script = ("1200:DOWN;1500:DOWN;1800:ENTER;2400:ENTER:900;"
                   "3800:DOWN;4050:DOWN;4300:DOWN;4550:DOWN;4800:DOWN;5100:ENTER;"
                   "6400:BACK;7200:QUIT")
    proc, out2 = run_case(program, open_script, seeded_save=out)
    require_success(proc, "open special blind box")
    assert out2 is not None and len(out2) == STATE_SIZE4
    badges2, rares2, special_eggs2, _, _ = struct.unpack_from("<HHBHB", out2, 64)
    assert badges2 == badges and bin(rares2).count("1") == 1 and special_eggs2 == 1

    # 3. Start Fresh + pick a new fish wipes all badges, rare unlocks, special eggs, hidden mask, and tank style.
    proc, out3 = run_case(program, START_FRESH_PICK_SCRIPT, seeded_save=out2)
    require_success(proc, "start fresh wipes badges")
    assert out3 is not None and len(out3) == STATE_SIZE4
    badges3, rares3, special_eggs3, hidden3, style3 = struct.unpack_from("<HHBHB", out3, 64)
    assert (badges3, rares3, special_eggs3, hidden3, style3) == (0, 0, 0, 0, 0)
    print("  badges & rares: FSH4 award, blind-box open, and Start Fresh full wipe OK")


def main() -> int:
    parser = argparse.ArgumentParser(description="Test the Fish Tank in the native simulator")
    parser.add_argument("--program", type=Path, default=DEFAULT_PROGRAM)
    parser.add_argument("--timeout", type=float, default=25.0)
    args = parser.parse_args()
    if not args.program.exists():
        raise SystemExit(f"Simulator program not found: {args.program}")

    print(f"Testing Fish Tank in {args.program}")
    case_fresh_tank(args.program)
    case_no_species_no_save(args.program)
    case_legacy_migration(args.program)
    case_legacy_chooser(args.program)
    case_render_matrix(args.program)
    case_rank_unlock_announcements(args.program)
    case_sleep_screen(args.program)
    case_start_fresh(args.program)
    case_mystery_eggs(args.program)
    case_egg_cadence(args.program)
    case_badges_and_rares(args.program)
    print("Fish Tank simulator test passed: growth stages/species invariant, migration, tools, Start Fresh, "
          "mystery eggs, egg cadence, badges/rares and save OK")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
