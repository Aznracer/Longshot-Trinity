#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Aznracer and the Longshot Trinity contributors (NOTICE)
"""The Christmas event's pack (christmas.pack.xz), made from Longshot PC's own Christmas mod: game/mods/christmas, by omgitsgela, CC0-1.0.

  python3 ps5/christmas/bake.py --mod <longshot>/game/mods/christmas

Nothing of the game's is in it: the models, their textures, the snowflakes and the bulb are omgitsgela's own, and the rest is where
they stand. It needs Pillow, numpy and etcpak, and is run by hand when the mod changes: the build takes the pack as it lies here.

The pack: a header of u32 ('TXM1', the sections' count, then offset and bytes of each), and its sections, in the order of SECTIONS.
gpu/vk/festive_pack.h reads it, and gives the first eight to the GPU as they are (shaders/festive.glsl)."""
import argparse
import hashlib
import io
import json
import lzma
import math
import os
import struct

import numpy as np

SECTIONS = ("vertices", "materials", "instances", "bulbs", "cords", "rooms", "indices", "draws", "maps", "textures", "sprites")
TEX, SPRITE = 512, 64
COLOURS = 5
SNOWY = {"HyruleField", "Market", "HyruleCastle", "GanonCastle", "KakarikoVillage", "Graveyard", "DeathMountainTrail", "KokiriForest", "LostWood",
         "SacredForestMeadow", "ZoraRiver", "ZoraFountain", "GerudoValley", "GerudoFortress"}   # (src/snow/maps.ts)
NOT_SNOWY = {"ZoraFountain_Adult"}   # (its own winter, until the Water Temple is done)
LIT_REACH, LIT_STRENGTH, LIT_WARM = 6.0, 0.85, (255, 214, 170)   # (src/props/ambient.ts)
RIDERS = ("Enemy_Tektite", "Enemy_Tektite_Blue")   # (gpu/vk/vk_festive.cpp kRiders)
ROOM_MARGIN, ROOM_INSET, INDOORS = 1.0, 1.2, (12.0, 140.0)
CAM_HEADROOM = 6.0


def glb(path):
    b = open(path, "rb").read()
    n = struct.unpack("<I", b[12:16])[0]
    j, raw = json.loads(b[20:20 + n]), b[28 + n:]

    def view(i):
        v = j["bufferViews"][i]
        return raw[v.get("byteOffset", 0):][:v["byteLength"]], v.get("byteStride", 0)

    def accessor(i):
        a = j["accessors"][i]
        kind = {5120: "i1", 5121: "u1", 5122: "<i2", 5123: "<u2", 5125: "<u4", 5126: "<f4"}[a["componentType"]]
        width = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4}[a["type"]]
        data, stride = view(a["bufferView"])
        data = data[a.get("byteOffset", 0):]
        each = np.dtype(kind).itemsize * width
        if stride and stride != each:
            data = b"".join(data[k * stride:k * stride + each] for k in range(a["count"]))
        out = np.frombuffer(data, kind, a["count"] * width).reshape(a["count"], width)
        if a.get("normalized"):
            out = out.astype(np.float64) / np.iinfo(np.dtype(kind)).max
        return out
    return j, view, accessor


def matrix(node):
    if "matrix" in node:
        return np.array(node["matrix"], np.float64).reshape(4, 4).T
    m = np.eye(4)
    x, y, z, w = node.get("rotation", (0, 0, 0, 1))
    m[:3, :3] = np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                          [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                          [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]]) @ np.diag(node.get("scale", (1, 1, 1)))
    m[:3, 3] = node.get("translation", (0, 0, 0))
    return m


def octahedral(n):
    """Unit vectors as two snorm16 (the usual octahedral map)"""
    n = n / np.maximum(1e-9, np.abs(n).sum(1, keepdims=True))
    low = n[:, 2] < 0
    x, y = n[:, 0].copy(), n[:, 1].copy()
    x[low], y[low] = ((1 - np.abs(n[:, 1])) * np.where(n[:, 0] >= 0, 1, -1))[low], ((1 - np.abs(n[:, 0])) * np.where(n[:, 1] >= 0, 1, -1))[low]
    return np.round(np.stack([x, y], 1) * 32767).astype("<i2")


class Textures:
    """Each picture once: the models carry their own copies, some made smaller"""

    def __init__(self):
        self.all = []   # (name, picture at TEX, its own width)

    def layer(self, name, data):
        from PIL import Image
        im = Image.open(io.BytesIO(data)).convert("RGB")
        small = np.asarray(im.resize((64, 64), Image.BOX), np.float64)
        for i, (n, _, width, seen) in enumerate(self.all):
            if n == name and np.mean((seen - small) ** 2) < 20:
                if im.size[0] > width:
                    self.all[i] = (n, self.at_size(im), im.size[0], small)
                return i
        self.all.append((name, self.at_size(im), im.size[0], small))
        return len(self.all) - 1

    @staticmethod
    def at_size(im):
        from PIL import Image
        return im if im.size == (TEX, TEX) else im.resize((TEX, TEX), Image.LANCZOS)


def halves(im):
    """The picture's levels down to one texel, averaged in linear light"""
    a = np.asarray(im, np.float64) / 255
    colour = a[..., :3]
    lin = np.where(colour <= 0.04045, colour / 12.92, ((colour + 0.055) / 1.055) ** 2.4)
    alpha = a[..., 3:4] if a.shape[2] == 4 else np.ones(a.shape[:2] + (1,))
    while True:
        s = np.where(lin <= 0.0031308, lin * 12.92, 1.055 * np.maximum(lin, 1e-9) ** (1 / 2.4) - 0.055)
        yield np.round(np.concatenate([s, alpha], 2).clip(0, 1) * 255).astype(np.uint8)
        if lin.shape[0] == 1:
            return
        mean = lambda v: (v[0::2, 0::2] + v[1::2, 0::2] + v[0::2, 1::2] + v[1::2, 1::2]) / 4
        lin, alpha = mean(lin), mean(alpha)


def bc7(level):
    import etcpak
    p = etcpak.BC7CompressBlockParams()
    p.init_linear_weights()
    n = level.shape[0]
    if n < 4:   # (a level smaller than a block fills one)
        level = np.tile(level, (4 // n, 4 // n, 1))
    return etcpak.compress_bc7(level.tobytes(), level.shape[1], level.shape[0], p)


def linear(c):
    return c / 12.92 if c <= 0.04045 else ((c + 0.055) / 1.055) ** 2.4


def rgb(hexed):
    return [int(hexed[i:i + 2], 16) for i in (1, 3, 5)]


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--mod", required=True)
    ap.add_argument("--out", default=os.path.join(os.path.dirname(os.path.abspath(__file__)), "christmas.pack.xz"))
    a = ap.parse_args()
    data = lambda n: json.load(open(os.path.join(a.mod, "data", n), encoding="utf-8"))
    props, strings, rooms, ambients = data("props.json"), data("lights.json")["strings"], data("rooms.json"), data("ambients.json")
    props = props if isinstance(props, list) else next(v for v in props.values() if isinstance(v, list))
    placed, riding = [p for p in props if not p.get("attach")], [p for p in props if p.get("attach")]
    used = sorted({p["prop"] for p in props})

    # the models: each one mesh, its parts' materials by vertex
    textures, materials, models = Textures(), [], {}
    vertices, indices = b"", b""
    nv = ni = 0
    for name in used:
        j, view, accessor = glb(os.path.join(a.mod, "models", name + ".glb"))
        of = []
        for m in j["materials"]:
            p = m["pbrMetallicRoughness"]
            t = p.get("baseColorTexture")
            layer = -1
            if t:
                im = j["images"][j["textures"][t["index"]]["source"]]
                layer = textures.layer(im.get("name", ""), view(im["bufferView"])[0])
            key = tuple(p.get("baseColorFactor", (1, 1, 1, 1))[:3]) + (float(layer),)
            if key not in materials:
                materials.append(key)
            of.append(materials.index(key))
        parts = []

        def walk(i, parent):
            node = j["nodes"][i]
            m = parent @ matrix(node)
            if "mesh" in node:
                for p in j["meshes"][node["mesh"]]["primitives"]:
                    at = p["attributes"]
                    pos = accessor(at["POSITION"]).astype(np.float64) @ m[:3, :3].T + m[:3, 3]
                    nor = accessor(at["NORMAL"]).astype(np.float64) @ np.linalg.inv(m[:3, :3])
                    parts.append((pos, nor, accessor(at["TEXCOORD_0"]).astype(np.float64) if "TEXCOORD_0" in at else
                                  np.zeros((len(pos), 2)), accessor(p["indices"]).astype(np.int64).ravel(), of[p["material"]],
                                  np.linalg.det(m[:3, :3]) < 0))
            for c in node.get("children", []):
                walk(c, m)
        for root in j["scenes"][j.get("scene", 0)]["nodes"]:
            walk(root, np.eye(4))
        low = np.min([p[0].min(0) for p in parts], 0)
        size = float((np.max([p[0].max(0) for p in parts], 0) - low).max())
        first_v, first_i, base = nv, ni, 0
        for pos, nor, uv, idx, mat, mirrored in parts:
            n = len(pos)
            v = np.zeros(n, [("p", "<u2", 3), ("m", "<u2"), ("n", "<i2", 2), ("uv", "<i2", 2)])
            v["p"], v["m"], v["n"] = np.round((pos - low) / size * 65535), mat, octahedral(nor)
            shift = np.floor(uv.min(0) + 0.5 * (uv.max(0) - uv.min(0)))   # (the texture repeats: whole turns are nothing)
            t = (uv - shift) * 2048
            if np.abs(t).max() > 32767:
                raise SystemExit("%s: its texture coordinates go too far (%.1f)" % (name, np.abs(t).max() / 2048))
            v["uv"] = np.round(t)
            vertices += v.tobytes()
            tri = idx.reshape(-1, 3)[:, ::-1] if mirrored else idx.reshape(-1, 3)
            indices += (tri.ravel() + base).astype("<u2").tobytes()
            base += n
            nv += n
            ni += len(idx)
        if base > 65535:
            raise SystemExit("%s: %d vertices" % (name, base))
        models[name] = (first_i, ni - first_i, first_v, low, size)
        print("%-16s %6d vertices %6d triangles, %.2f m" % (name, base, (ni - first_i) // 3, size))

    def in_room(where, x, y, z):
        for r in rooms.get(where, []):
            dx, dz, c, s = x - r["at"][0], z - r["at"][1], math.cos(r["turn"]), math.sin(r["turn"])
            if (abs(dx * c + dz * s) < r["half"][0] - ROOM_INSET and abs(-dx * s + dz * c) < r["half"][1] - ROOM_INSET and
                    r["floor"] - ROOM_MARGIN < y < r.get("ceiling", r["top"]) + ROOM_MARGIN):
                return True
        return False

    # each map's: its props by model, its bulbs, its cords, its rooms. What two maps share lies there once
    names = sorted(set(rooms) | {p["map"] for p in props} | {s["map"] for s in strings})
    sections = {k: b"" for k in SECTIONS}
    lie = {}

    def share(section, blob, each):
        key = (section, hashlib.sha256(blob).digest())
        if key not in lie:
            lie[key] = len(sections[section]) // each
            sections[section] += blob
        return lie[key], len(blob) // each
    for where in names:
        amb = {**ambients["default"], **ambients["maps"].get(where, {})}
        mine = [p for p in placed if p["map"] == where]
        trees = [(p["x"], p["z"]) for p in mine if p["prop"] == "tree-decorated"]
        draws = b""
        for model in sorted({p["prop"] for p in mine}):
            first_i, count, first_v, low, size = models[model]
            blob = b""
            for p in (q for q in mine if q["prop"] == model):
                yaw, pitch, scale = math.radians(p.get("yaw", 0)), math.radians(p.get("pitch", 0)), p.get("scale", 1)
                sy, cy, sp, cp = math.sin(yaw), math.cos(yaw), math.sin(pitch), math.cos(pitch)
                m = np.array([[cy, -sy * sp, sy * cp], [0, cp, sp], [-sy, -cy * sp, cy * cp]]) * scale   # (rotation_from_angles, no roll)
                at = np.array([p["x"], p["y"], p["z"]]) + m @ low   # (the vertices are fractions of the model's box)
                inside = in_room(where, p["x"], p["y"], p["z"])
                near = min([LIT_REACH] + [math.hypot(p["x"] - x, p["z"] - z) for x, z in trees])
                warm = (1 - near / LIT_REACH) * LIT_STRENGTH
                tint = rgb(p["tint"]) if p.get("tint") else [c + (w - c) * warm for c, w in zip(rgb(amb["indoor" if inside else "outdoor"]), LIT_WARM)]
                solid, gone = INDOORS if inside else (amb["fogStart"], amb["fogEnd"])
                r = m * size
                blob += struct.pack("<20f", *r[0], at[0], *r[1], at[1], *r[2], at[2], *(c / 255 for c in tint), 1.0 if inside else 0.0, solid, gone, 0, 0)
            first, n = share("instances", blob, 80)
            draws += struct.pack("<5I", first_i, count, first_v, first, n)
        bulbs, cords, colour = b"", b"", 0
        for s in (q for q in strings if q["map"] == where):
            n = max(2, s["bulbs"])
            f, t, sag = np.array(s["from"], float), np.array(s["to"], float), s["sag"]
            point = lambda k: f + (t - f) * k - np.array([0, sag * 4 * k * (1 - k), 0])
            for i in range(n):
                at = point(i / (n - 1))
                bulbs += struct.pack("<4f", at[0], at[1] - 0.03, at[2], (colour + i) % COLOURS)
            pieces = min(8, n - 1)
            for k in range(pieces):
                cords += struct.pack("<8f", *point(k / pieces), 0, *point((k + 1) / pieces), 0)
            colour += s["bulbs"]
        # what rides an actor (src/props/hang.ts: a Tektite's hat): one row to be turned and moved with each of them, its colour the map's
        rider, kind = b"", 0
        for p in (q for q in riding if q["map"] == where):
            if rider:
                raise SystemExit("%s: more than one kind of rider" % where)
            first_i, count, first_v, low, size = models[p["prop"]]
            m = np.eye(3) * p.get("scale", 1)
            at, r = np.array([0, p.get("up", 0.6), 0]) + m @ low, m * size
            tint = rgb(p["tint"]) if p.get("tint") else rgb(amb["outdoor"])
            first, n = share("instances", struct.pack("<20f", *r[0], at[0], *r[1], at[1], *r[2], at[2], *(c / 255 for c in tint), 0, 0, 0.001, 0, 0), 80)
            rider, kind = struct.pack("<5I", first_i, count, first_v, first, n), RIDERS.index(p["attach"])
        walls = b""
        for r in rooms.get(where, []):
            way = r.get("passage", {"length": 0, "half": 0})
            walls += struct.pack("<12f", *r["at"], *r["half"], math.cos(r["turn"]), math.sin(r["turn"]), r["floor"], r["top"],
                                 r.get("ceiling", r["top"] + CAM_HEADROOM), way["length"], way["half"], 0)
        plain = where.replace("_Alternative", "").rsplit("_", 1)[0]
        snows = plain in SNOWY and where not in NOT_SNOWY
        if not (draws or bulbs or snows or rider):
            continue
        sections["maps"] += struct.pack("<48s9I3I", where.encode(), *share("draws", draws, 20), *share("bulbs", bulbs, 16), *share("cords", cords, 32),
                                        *share("rooms", walls, 48), int(snows), *share("draws", rider, 20), kind)
        print("%-32s %3d props, %4d bulbs, %4d cords, %2d rooms%s%s" % (where, len(mine), len(bulbs) // 16, len(cords) // 32, len(walls) // 48, ", snow" if snows else "",
                                                                         ", hats on " + RIDERS[kind] if rider else ""))
    sections["vertices"], sections["indices"] = vertices, indices
    sections["materials"] = b"".join(struct.pack("<4f", *m) for m in materials)
    levels = [[bc7(l) for l in halves(t[1])] for t in textures.all]
    sections["textures"] = b"".join(levels[k][l] for l in range(len(levels[0])) for k in range(len(levels)))
    from PIL import Image
    sprites = [list(halves(Image.open(os.path.join(a.mod, *n)).convert("RGBA"))) for n in (("images", "flake-0.png"), ("images", "flake-1.png"), ("images", "flake-2.png"),
                                                                                         ("icons", "bulb.png"))]
    if any(s[0].shape[0] != SPRITE for s in sprites):
        raise SystemExit("the snowflakes or the bulb are not %d texels" % SPRITE)
    sections["sprites"] = b"".join(sprites[k][l].tobytes() for l in range(len(sprites[0])) for k in range(4))
    # (the header; each section on 256 bytes)
    out = b""
    head = [0x314D5854, len(SECTIONS), len(textures.all), 0]
    at = 256
    for k in SECTIONS:
        head += [at, len(sections[k])]
        out += sections[k] + b"\0" * (-len(sections[k]) % 256)
        at += len(sections[k]) + (-len(sections[k]) % 256)
    whole = struct.pack("<%dI" % len(head), *head).ljust(256, b"\0") + out
    with open(a.out, "wb") as f:   # (the build unpacks it)
        f.write(lzma.compress(whole, preset=9 | lzma.PRESET_EXTREME))
    print("%d textures: %s" % (len(textures.all), ", ".join(t[0] for t in textures.all)))
    print("%d materials, %d vertices, %d triangles; %s" % (len(materials), nv, ni // 3, ", ".join("%s %d KB" % (k, len(sections[k]) >> 10) for k in SECTIONS)))
    print("%s: %.1f MB, %.1f MB packed" % (a.out, len(whole) / 1e6, os.path.getsize(a.out) / 1e6))


if __name__ == "__main__":
    main()
