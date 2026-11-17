#!/usr/bin/env python3
"""Generate the CC0 dice model fixture used by the entity-model acceptance.

The model is a unit cube with two transform clips: `tumble` rotates it a
quarter turn around Y and back, and `land_6` squashes and restores it. It is
deliberately tiny, self-contained and deterministic: the checked-in bytes and
their documented SHA-256 must not drift.
"""

import json
import math
import pathlib
import struct

POSITIONS = [
    (-0.5, -0.5, -0.5), (0.5, -0.5, -0.5), (0.5, 0.5, -0.5), (-0.5, 0.5, -0.5),
    (-0.5, -0.5, 0.5), (0.5, -0.5, 0.5), (0.5, 0.5, 0.5), (-0.5, 0.5, 0.5),
]
INDICES = [
    0, 1, 2, 0, 2, 3, 4, 6, 5, 4, 7, 6,
    0, 4, 5, 0, 5, 1, 1, 5, 6, 1, 6, 2,
    2, 6, 7, 2, 7, 3, 3, 7, 4, 3, 4, 0,
]
TUMBLE_TIMES = [0.0, 0.5, 1.0]
TUMBLE_ROTATIONS = [(0.0, 0.0, 0.0, 1.0), (0.0, math.sin(math.pi / 4), 0.0, math.sin(math.pi / 4)), (0.0, 0.0, 0.0, 1.0)]
LAND_TIMES = [0.0, 0.25, 0.5]
LAND_SCALES = [(1.0, 1.0, 1.0), (1.2, 0.8, 1.2), (1.0, 1.0, 1.0)]


def main():
    chunks = []

    def add(values, fmt, pack):
        data = b"".join(struct.pack("<" + fmt, *(pack(value))) if isinstance(value, tuple) else struct.pack("<" + fmt, value) for value in values)
        offset = sum(len(data) for data, _ in chunks)
        chunks.append((data, offset))
        return offset

    add(POSITIONS, "3f", tuple)
    add(INDICES, "H", int)
    add(TUMBLE_TIMES, "f", float)
    add(TUMBLE_ROTATIONS, "4f", tuple)
    add(LAND_TIMES, "f", float)
    add(LAND_SCALES, "3f", tuple)

    binary = b"".join(chunk[0] for chunk in chunks)
    binary += b"\x00" * ((-len(binary)) % 4)
    views = [{"buffer": 0, "byteOffset": offset, "byteLength": len(data)} for data, offset in chunks]
    views[0]["target"] = 34962
    views[1]["target"] = 34963

    gltf = {
        "asset": {"version": "2.0", "generator": "uni dice fixture"},
        "extensionsUsed": ["KHR_materials_unlit"],
        "scene": 0,
        "scenes": [{"nodes": [0]}],
        "nodes": [{"mesh": 0, "name": "Dice"}],
        "meshes": [{"primitives": [{"attributes": {"POSITION": 0}, "indices": 1, "material": 0}]}],
        "materials": [{
            "extensions": {"KHR_materials_unlit": {}},
            "pbrMetallicRoughness": {"baseColorFactor": [0.85, 0.2, 0.2, 1.0], "metallicFactor": 0.0, "roughnessFactor": 1.0},
        }],
        "buffers": [{"byteLength": len(binary)}],
        "bufferViews": views,
        "accessors": [
            {"bufferView": 0, "componentType": 5126, "count": len(POSITIONS), "type": "VEC3", "min": [-0.5, -0.5, -0.5], "max": [0.5, 0.5, 0.5]},
            {"bufferView": 1, "componentType": 5123, "count": len(INDICES), "type": "SCALAR"},
            {"bufferView": 2, "componentType": 5126, "count": len(TUMBLE_TIMES), "type": "SCALAR", "min": [0.0], "max": [1.0]},
            {"bufferView": 3, "componentType": 5126, "count": len(TUMBLE_ROTATIONS), "type": "VEC4"},
            {"bufferView": 4, "componentType": 5126, "count": len(LAND_TIMES), "type": "SCALAR", "min": [0.0], "max": [0.5]},
            {"bufferView": 5, "componentType": 5126, "count": len(LAND_SCALES), "type": "VEC3"},
        ],
        "animations": [
            {"name": "tumble", "samplers": [{"input": 2, "output": 3}], "channels": [{"sampler": 0, "target": {"node": 0, "path": "rotation"}}]},
            {"name": "land_6", "samplers": [{"input": 4, "output": 5}], "channels": [{"sampler": 0, "target": {"node": 0, "path": "scale"}}]},
        ],
    }

    json_bytes = json.dumps(gltf, separators=(",", ":")).encode("utf-8")
    json_bytes += b" " * ((-len(json_bytes)) % 4)
    total = 12 + 8 + len(json_bytes) + 8 + len(binary)
    glb = struct.pack("<III", 0x46546C67, 2, total)
    glb += struct.pack("<II", len(json_bytes), 0x4E4F534A) + json_bytes
    glb += struct.pack("<II", len(binary), 0x004E4942) + binary

    out = pathlib.Path(__file__).resolve().parent.parent / "mods/test/assets/dice/dice.glb"
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_bytes(glb)
    print(f"{out}: {len(glb)} bytes")


if __name__ == "__main__":
    main()
