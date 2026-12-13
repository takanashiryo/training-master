"""Exercise the offline generator and lookup verifier on disposable DLL copies."""
from pathlib import Path
import re
import struct
import subprocess
import sys
import tempfile


def run(expected, *args):
    result = subprocess.run(args, capture_output=True, text=True, errors="replace")
    output = result.stdout + result.stderr
    if result.returncode != expected:
        raise RuntimeError(f"{args} returned {result.returncode}, expected {expected}\n{output}")
    return output


def file_offset(data, pe, rva):
    count = struct.unpack_from("<H", data, pe + 6)[0]
    table = pe + 24 + struct.unpack_from("<H", data, pe + 20)[0]
    for i in range(count):
        start, size, raw = struct.unpack_from("<III", data, table + i * 40 + 12)
        if start <= rva < start + size:
            return raw + rva - start
    raise ValueError(f"Unmapped RVA {rva:#x}")


def test(generator, verifier, sample, folder):
    data = bytearray(sample.read_bytes())
    pe = struct.unpack_from("<I", data, 0x3C)[0]
    test_dll = folder / "renamed.dll"
    # A changed overlay alters the file digest but leaves the mapped PE intact.
    test_dll.write_bytes(data + b"unrelated overlay")
    report = run(0, verifier, test_dll)
    version = re.search(r"Fixed profile (\d{10})", report)[1]
    entry = int(re.search(r"world_update RVA 0x([0-9a-f]+)", report)[1], 16)
    for offset, delta in ((8, 1), (40, 1), (80, 4096)):
        changed = data.copy()
        value = struct.unpack_from("<I", data, pe + offset)[0]
        struct.pack_into("<I", changed, pe + offset, value + delta)
        test_dll.write_bytes(changed)
        assert "No fixed profile" in run(3, verifier, test_dll)

    # The developer tool must handle an unregistered PE independently of lookup.
    timestamp = struct.unpack_from("<I", data, pe + 8)[0]
    ep = struct.unpack_from("<I", data, pe + 40)[0]
    generated = folder / f"profile_{timestamp:08x}_{ep:08x}.inc"
    run(0, generator, test_dll, version, folder)
    original = generated.read_text()
    assert ".world_update={" + hex(entry) + "," in original
    assert "already exists" in run(1, generator, test_dll, version, folder)
    assert generated.read_text() == original
    revised = folder / "revised.inc"
    run(0, generator, test_dll, version, revised, "flags=96")
    assert revised.read_text() == re.sub(r"\.flags=\d+,", ".flags=96,", original)

    # Explicit overrides must either receive new guards or remain blocked drafts.
    invalid = folder / "bad-point.inc"
    run(2, generator, test_dll, version, invalid, "judge=0x1")
    assert "judge: outside executable section" in invalid.read_text()
    assert "Unknown override" in run(1, generator, test_dll, version, invalid.with_suffix(".new"), "typo=5")

    # The original identity with a damaged required method must fail closed.
    data[file_offset(data, pe, entry)] ^= 1
    test_dll.write_bytes(data)
    assert "world_update: entry bytes changed" in run(3, verifier, test_dll)
    draft = folder / "incomplete.inc"
    run(2, generator, test_dll, version, draft)
    text = draft.read_text()
    assert text.startswith("#error") and "REVIEW" in text and "world_update" in text
    assert ".serialize_result={0x0}" not in text and ".serialize_result={" in text


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(dir=Path.cwd()) as directory:
        test(*map(Path, sys.argv[1:]), Path(directory))
