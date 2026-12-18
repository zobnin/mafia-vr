#!/usr/bin/env python3
"""Share identical translated switch bodies in a local Quest build.

PCRecomp emits a whole copy of some large functions for each additional
entry point. Keep every public entry and its initial jump. Merge only when
both the local declarations and the instructions match byte for byte.
Run after native_hooks and splice_loops, never against hand-written sources.
"""
from collections import defaultdict
from pathlib import Path
import re

FUNCTION = re.compile(
    rb"^void (recomp_\w+_([0-9A-F]{8}))\(void\) \{\n"
    rb"((?:    [^\n]*\n){1,16})    RECOMP_ENTER\(0x\2u\);\n\n    goto L_\2;\n"
    rb"(\nL_[0-9A-F]{8}:\n[\s\S]*?^\})$", re.M)


def compact(data):
    groups = defaultdict(list)
    for match in FUNCTION.finditer(data):
        _, entry, declarations, body = match.groups()
        if b"\nL_" + entry + b":\n" in body:
            groups[declarations, body].append(match)
    parts = []
    start = 0
    for match in FUNCTION.finditer(data):
        name, entry, declarations, body = match.groups()
        copies = groups.get((declarations, body), ())
        if len(copies) < 2 or b"\nL_" + entry + b":\n" not in body:
            continue
        parts.append(data[start:match.start()])
        common = b"shared_" + copies[0][1]
        if match.start() == copies[0].start():
            parts += [b"static __attribute__((noinline)) void " + common + b"(uint32_t entry_va) {\n",
                      declarations, b"    RECOMP_ENTER(entry_va);\n    switch (entry_va) {\n"]
            for copy in copies:
                parts.append(b"    case 0x%sU: goto L_%s;\n" % (copy[2], copy[2]))
            parts += [b"    default: __builtin_unreachable();\n    }\n", body, b"\n"]
        parts.append(b"void %s(void) { %s(0x%sU); }" % (name, common, entry))
        start = match.end()
    parts.append(data[start:])
    return b''.join(parts)


def split_large(path, data):
    """Parallelize the largest switch-heavy unit. Keep hook wrappers together."""
    if len(data) < 24 * 1024 * 1024:
        return False
    head, sep, body = data.partition(b'#include <string.h>\n')
    if not sep:
        return False
    head += sep
    # Shared bodies have unique module + VA names. The wrappers that call
    # them can now be in different translation units, within the same .so.
    helper = rb"^static (__attribute__\(\(noinline\)\) void shared_recomp_\w+\(uint32_t entry_va\)) \{"
    for proto in re.findall(helper, body, re.M):
        head += proto + b";\n"
    body = re.sub(helper, rb"\1 {", body, flags=re.M)
    parts, start = [], 0
    for m in re.finditer(rb"^(?:void recomp_\w+\(void\) \{|/\* (?:native replacement|timing probe))", body, re.M):
        if body[m.start():m.start()+2] == b"/*":
            break
        if m.start() - start >= 2 * 1024 * 1024:
            parts.append(body[start:m.start()])
            start = m.start()
    if not parts:
        return False
    parts.append(body[start:])
    for i, part in enumerate(parts):
        dst = path.with_name(f"{path.stem}_part{i:02}.c") if i else path
        dst.write_bytes(head + part)
    print(f"{path.name}: split into {len(parts)} units")
    return True


if __name__ == "__main__":
    root = Path(__file__).resolve().parents[1] / "build/quest/gen"
    for f in sorted(root.glob("*/f_*.c")):
        original = f.read_bytes()
        result = compact(original)
        if split_large(f, result):
            continue
        if result != original:
            assert result.count(b"\nvoid recomp_") == original.count(b"\nvoid recomp_")
            tmp = f.with_suffix(".tmp")
            tmp.write_bytes(result)
            tmp.replace(f)
            print(f"{f.parent.name}/{f.name}: {len(original):,} -> {len(result):,}")
