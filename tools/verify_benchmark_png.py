"""Verify full benchmark exports without allocating their full decoded images."""
from __future__ import annotations
import argparse
import hashlib
import json
from pathlib import Path
import struct
import zlib


def verify(path: Path, expected_size: list[int]) -> dict:
    decoder = zlib.decompressobj()
    total = 0
    header_seen = False
    with path.open("rb") as file:
        if file.read(8) != b"\x89PNG\r\n\x1a\n":
            raise ValueError(f"Invalid PNG signature: {path}")
        while True:
            length = struct.unpack(">I", file.read(4))[0]
            if length > 1024 * 1024:
                raise ValueError("Unexpectedly large chunk in strip-generated PNG")
            kind, data = file.read(4), file.read(length)
            crc = struct.unpack(">I", file.read(4))[0]
            if zlib.crc32(data, zlib.crc32(kind)) & 0xFFFFFFFF != crc:
                raise ValueError(f"Invalid chunk CRC: {path}")
            if kind == b"IHDR":
                if header_seen:
                    raise ValueError(f"Duplicate IHDR: {path}")
                header_seen = True
                size = list(struct.unpack(">II", data[:8]))
                if size != expected_size or data[8:] != b"\x08\x06\x00\x00\x00":
                    raise ValueError(f"Unexpected image format or dimensions: {path}")
            if kind == b"IDAT":
                if not header_seen:
                    raise ValueError(f"IDAT before IHDR: {path}")
                pending = data
                while pending:
                    total += len(decoder.decompress(pending, 65536))
                    pending = decoder.unconsumed_tail
            if kind == b"IEND":
                if not header_seen or length or file.read(1):
                    raise ValueError(f"Unexpected data after IEND: {path}")
                break
    total += len(decoder.flush())
    width, height = expected_size
    if not decoder.eof or decoder.unused_data or total != height * (width * 4 + 1):
        raise ValueError(f"Incomplete decoded pixels: {path}")
    with path.open("rb") as file:
        digest = hashlib.file_digest(file, "sha256").hexdigest()
    return {"path": str(path), "size": expected_size, "compressed_bytes": path.stat().st_size,
            "decoded_bytes": total, "all_chunk_crc_valid": True,
            "sha256": digest}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", nargs="?", default="build/benchmarks")
    parser.add_argument("--directories", nargs="+", type=Path,
                        help="Benchmark directories containing report.json and both full PNGs")
    args = parser.parse_args()
    root = Path(args.root)
    results = []
    directories = args.directories or [root / f"1000-{goal}" for goal in ("stable", "earliest", "continuity")]
    for directory in directories:
        report = json.loads((directory / "report.json").read_text(encoding="utf-8"))
        if not report["validated"]:
            raise ValueError(f"Benchmark failed: {directory}")
        for name, key in (("gantt-full.png", "gantt_full_size"), ("network-full.png", "network_full_size")):
            results.append(verify(directory / name, report[key]))
    (root / "png-validation.json").write_text(json.dumps(results, indent=2), encoding="utf-8")
    print(f"Verified {len(results)} full PNG exports: dimensions, all CRCs, complete zlib streams, SHA256")
