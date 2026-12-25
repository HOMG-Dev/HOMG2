"""Bake local indirect-light visibility for the Snowford building kits. No level import."""
import argparse
from pathlib import Path
import struct

import cv2
import numpy as np
from scipy.ndimage import distance_transform_edt

import buildings

OUTPUT = Path(__file__).resolve().parents[2] / "Content/Maps/Snowford/Lighting/Rooms.bin"
STEP = .15  # metres


class Floors:
    def __init__(self):
        self.layers = []

    def mesh(self, key, group, materials, positions, normals, uv, colors, faces, **options):
        if not key.endswith("_Roof"):
            f = np.asarray(faces)
            # The authored glass is opaque for the base pass but admits diffuse daylight.
            keep = f[:, 3] != materials.index("Window")
            self.layers.append(np.asarray(positions)[f[keep, :3]])


def section(triangles, z, width, depth, shape):
    """Intersect actual walls, furniture, trim and openings with a horizontal plane."""
    a = triangles.reshape(-1, 3)
    b = np.roll(triangles, -1, axis=1).reshape(-1, 3)
    hit = (a[:, 2] > z) != (b[:, 2] > z)
    a, b = a[hit], b[hit]
    p = a[:, :2] + (b[:, :2] - a[:, :2]) * ((z-a[:, 2]) / (b[:, 2]-a[:, 2]))[:, None]
    pixels = (p / [width, depth] + .5) * shape[::-1] - .5
    lines = np.rint(pixels).astype(np.int32).reshape(-1, 2, 2)
    mask = np.zeros(shape, np.uint8)
    cv2.polylines(mask, list(lines), False, 1)
    return mask


def probe(triangles, z, width, depth, shape):
    # Integrate the azimuth visible through windows and doors in two horizontal bands.
    # Measure contact occlusion separately at skirting height and at torso height.
    y, x = np.indices(shape)
    sky = np.zeros(shape, np.float32)
    for height in (1.18, 1.86):
        solid = section(triangles, z+height, width, depth, shape)
        for angle in np.arange(24)*np.pi/12:
            dx, dy = np.cos(angle), np.sin(angle)
            blocked = np.zeros(shape, bool)
            for r in range(1, int(7/STEP)):
                i, j = x+round(dx*r), y+round(dy*r)
                inside = (i >= 0) & (j >= 0) & (i < shape[1]) & (j < shape[0])
                sky += (~inside & ~blocked) * (1-r*STEP/8)
                blocked |= ~inside
                blocked[inside] |= solid[j[inside], i[inside]] != 0
    sky = np.clip(cv2.GaussianBlur(sky/48, (0, 0), 1.4)*8, 0, 1)
    channels = []
    for height, radius in ((.21, .64), (1.26, .44)):
        solid = section(triangles, z+height, width, depth, shape)
        distance = distance_transform_edt(1-solid)*STEP
        accessible = 1 - np.exp(-distance/radius)
        channels.append(.27 + .73*accessible)
    # Identify rooms above the door lintels so a breach never floods adjacent rooms.
    lintel = section(triangles, z+2.91, width, depth, shape)
    lintel[[0, -1], :] = 1
    lintel[:, [0, -1]] = 1
    count, rooms, stats, _ = cv2.connectedComponentsWithStats(1-lintel, connectivity=4)
    keep = np.flatnonzero(stats[1:, cv2.CC_STAT_AREA] > 1.3/STEP**2)+1
    assert 1 <= len(keep) < 255
    zones = np.zeros(count, np.uint8)
    zones[keep] = np.arange(1, len(keep)+1)
    room = zones[rooms]
    nearest = distance_transform_edt(room == 0, return_distances=False, return_indices=True)
    room = room[tuple(nearest)]
    return np.dstack([np.rint(a*255).astype(np.uint8) for a in (*channels, sky)] + [room])


def bake():
    # Each kit stores centimetre dimensions followed by tightly packed floors, X fastest.
    records = bytearray(struct.pack("<4sI", b"SFO1", len(buildings.OPTIONS)+1))
    for kit in range(len(buildings.OPTIONS)+1):
        floors = Floors()
        hall = kit == len(buildings.OPTIONS)
        w, d, _ = buildings.public(floors) if hall else buildings.cottage(floors, kit)
        h = 3.35 if hall else 3.04
        shape = (round(d/STEP), round(w/STEP))
        data = [probe(t, buildings.F+i*h, w, d, shape) for i, t in enumerate(floors.layers)]
        print("Hall" if hall else f"House {kit:02}", shape, "rooms", [int(f[:, :, 3].max()) for f in data])
        records += struct.pack("<6I", round(w*100), round(d*100), round(h*100),
                               shape[1], shape[0], len(data))
        for layer in data:
            records += layer.tobytes()
    return records


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true", help="Compare with the cooked input without writing")
    args = parser.parse_args()
    payload = bake()
    if args.check:
        if OUTPUT.read_bytes() != payload:
            raise SystemExit("Room visibility is stale. Run bake_indirect.py to update.")
    else:
        OUTPUT.parent.mkdir(parents=True, exist_ok=True)
        OUTPUT.write_bytes(payload)
    print(OUTPUT.name, len(payload), "bytes")
