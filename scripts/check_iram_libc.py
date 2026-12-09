"""Verify wrapped libc symbols and IramSafeLibc.cpp.o stay strictly in IRAM."""

import os
import re
import subprocess


WRAPPED_LIBC_SYMBOLS = (
    "__wrap_memcpy",
    "__wrap_memmove",
    "__wrap_memcmp",
    "__wrap_strcmp",
    "__wrap_strncmp",
    "__wrap_strcpy",
    "__wrap_strncpy",
)

IRAM_LOW = 0x40370000
IRAM_HIGH = 0x403E0000
FLASH_TARGET_RE = re.compile(r"\b42[0-9a-fA-F]{6}\b")


def _tool_paths(env):
    compiler = os.path.basename(env.subst("$CC"))
    if not compiler.endswith("gcc"):
        raise RuntimeError(f"Cannot derive binutils from compiler: {compiler}")

    package = "toolchain-riscv32-esp" if compiler.startswith("riscv32-") else "toolchain-xtensa-esp-elf"
    toolchain_dir = env.PioPlatform().get_package_dir(package)
    if not toolchain_dir:
        raise RuntimeError(f"PlatformIO package is missing: {package}")

    prefix = compiler[:-3]
    bin_dir = os.path.join(toolchain_dir, "bin")
    return (
        os.path.join(bin_dir, f"{prefix}nm"),
        os.path.join(bin_dir, f"{prefix}objdump"),
        os.path.join(bin_dir, f"{prefix}readelf"),
    )


def _check_object_sections(readelf, obj_path):
    if not os.path.exists(obj_path):
        raise RuntimeError(f"Expected object file missing: {obj_path}")

    out = subprocess.check_output([readelf, "-SW", obj_path], text=True)
    bad = []
    # Match section header rows: [Nr] Name Type Addr Off Size ...
    row_re = re.compile(r"^\s*\[\s*\d+\]\s+(\S+)\s+\S+\s+[0-9a-fA-F]+\s+[0-9a-fA-F]+\s+([0-9a-fA-F]+)\s+")
    for line in out.splitlines():
        m = row_re.match(line)
        if not m:
            continue
        name, size_hex = m.group(1), m.group(2)
        size = int(size_hex, 16)
        if size > 0 and (name.startswith(".text") or name.startswith(".rodata")):
            bad.append(f"{name} (size=0x{size_hex})")
    return bad


def audit_iram_libc(target, source, env):
    del source
    elf_path = str(target[0])
    nm, objdump, readelf = _tool_paths(env)

    obj_path = os.path.join(env.subst("$BUILD_DIR"), "src", "platform", "IramSafeLibc.cpp.o")
    bad_sections = _check_object_sections(readelf, obj_path)
    if bad_sections:
        print("IramSafeLibc.cpp.o emitted non-IRAM sections:")
        print("  " + ", ".join(bad_sections))
        env.Exit(1)

    nm_out = subprocess.check_output([nm, "--defined-only", elf_path], text=True)
    sym_addrs = {}
    for line in nm_out.splitlines():
        parts = line.split()
        if len(parts) >= 3 and parts[2] in WRAPPED_LIBC_SYMBOLS:
            sym_addrs[parts[2]] = int(parts[0], 16)

    missing = [s for s in WRAPPED_LIBC_SYMBOLS if s not in sym_addrs]
    if missing:
        print("Missing wrapped libc symbols in ELF:", ", ".join(missing))
        env.Exit(1)

    out_of_iram = [
        f"{s}=0x{sym_addrs[s]:08x}"
        for s in WRAPPED_LIBC_SYMBOLS
        if not (IRAM_LOW <= sym_addrs[s] < IRAM_HIGH)
    ]
    if out_of_iram:
        print("Wrapped libc symbols outside IRAM [0x40370000, 0x403E0000):")
        print("  " + ", ".join(out_of_iram))
        env.Exit(1)

    flash_refs = []
    for sym in WRAPPED_LIBC_SYMBOLS:
        dis = subprocess.check_output([objdump, "-d", f"--disassemble={sym}", elf_path], text=True)
        for line in dis.splitlines():
            if FLASH_TARGET_RE.search(line):
                flash_refs.append(f"{sym}: {line.strip()}")
    if flash_refs:
        print("Wrapped libc symbols reference flash addresses:")
        print("\n".join("  " + r for r in flash_refs))
        env.Exit(1)

    print("IRAM libc audit passed: all 7 wrapped libc symbols verified in IRAM with zero flash calls")


Import("env")
env.AddPostAction("$BUILD_DIR/${PROGNAME}.elf", audit_iram_libc)
