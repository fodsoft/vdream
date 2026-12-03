#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
# SPDX-License-Identifier: GPL-3.0+

"""Turns assets/models/vritxy.glb into tests/vflash_model.h: the triangles of the
V.Flash test ROM as a graphics-engine vertex record (see core/vflash/ge.c).

Only the standard library is used. What it does with the model:
  - applies every node's transform and centres the model on the origin, scaled so its
    widest side is MODEL_SIZE units wide;
  - bakes the lighting into BGR555 vertex colours (the engine draws flat vertex colours);
  - the pupils and the mouth are textured quads in the file; the engine's textures need a
    surface upload the test ROM does without, so they are rebuilt as geometry from their
    textures' alpha;
  - writes one 0x44 record (triangle list, 3-word vertices: x|y, z, colour).

  python3 tools/glb_to_vflash.py [model.glb] [output.h]
"""
import json
import math
import struct
import sys
import zlib

MODEL_SIZE = 1.7
LIGHT = (-0.35, 0.45, 0.82)
# Colours (r, g, b) 0-255
BODY = (246, 246, 248)
EYE = (246, 246, 248)
BLACK = (24, 24, 34)


def read_glb(path):
    data = open(path, "rb").read()
    if data[:4] != b"glTF":
        raise SystemExit("not a .glb file")
    off, chunks = 12, []
    while off < len(data):
        size, kind = struct.unpack_from("<I4s", data, off)
        chunks.append(data[off + 8:off + 8 + size])
        off += 8 + size
    return json.loads(chunks[0]), chunks[1]


def accessor(doc, blob, index):
    acc = doc["accessors"][index]
    view = doc["bufferViews"][acc["bufferView"]]
    comps = {"SCALAR": 1, "VEC2": 2, "VEC3": 3}[acc["type"]]
    fmt = {5126: "f", 5123: "H", 5125: "I"}[acc["componentType"]]
    base = view.get("byteOffset", 0) + acc.get("byteOffset", 0)
    values = struct.unpack_from("<%d%s" % (acc["count"] * comps, fmt), blob, base)
    return [values[i:i + comps] for i in range(0, len(values), comps)] if comps > 1 else list(values)


def png_pixels(raw):
    """8-bit grey+alpha or RGBA, non-interlaced PNG -> (width, height, rows of (r, g, b, a))."""
    pos, idat, width, height, bpp, color = 8, b"", 0, 0, 4, 6
    while pos < len(raw):
        size, kind = struct.unpack_from(">I4s", raw, pos)
        body = raw[pos + 8:pos + 8 + size]
        if kind == b"IHDR":
            width, height, depth, color, _, _, interlace = struct.unpack(">IIBBBBB", body)
            if depth != 8 or color not in (4, 6) or interlace:
                raise SystemExit("only 8-bit grey+alpha or RGBA PNG textures are supported")
            bpp = 2 if color == 4 else 4
        elif kind == b"IDAT":
            idat += body
        pos += 12 + size
    data, stride, rows, prev = zlib.decompress(idat), width * bpp, [], bytes(width * bpp)
    for y in range(height):
        kind = data[y * (stride + 1)]
        line = bytearray(data[y * (stride + 1) + 1:(y + 1) * (stride + 1)])
        for i in range(stride):
            a = line[i - bpp] if i >= bpp else 0
            b = prev[i]
            c = prev[i - bpp] if i >= bpp else 0
            if kind == 1:
                line[i] = (line[i] + a) & 255
            elif kind == 2:
                line[i] = (line[i] + b) & 255
            elif kind == 3:
                line[i] = (line[i] + (a + b) // 2) & 255
            elif kind == 4:
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                line[i] = (line[i] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 255
        prev = bytes(line)
        if color == 4:
            rows.append([(line[x * 2], line[x * 2], line[x * 2], line[x * 2 + 1]) for x in range(width)])
        else:
            rows.append([tuple(line[x * 4:x * 4 + 4]) for x in range(width)])
    return width, height, rows


def quat_matrix(q):
    x, y, z, w = q
    return [[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
            [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
            [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]]


def transform(node, p):
    m = quat_matrix(node.get("rotation", [0, 0, 0, 1]))
    s = node.get("scale", [1, 1, 1])
    t = node.get("translation", [0, 0, 0])
    q = [p[i] * s[i] for i in range(3)]
    return tuple(sum(m[r][c] * q[c] for c in range(3)) + t[r] for r in range(3))


def rotate_only(node, n):
    m = quat_matrix(node.get("rotation", [0, 0, 0, 1]))
    return tuple(sum(m[r][c] * n[c] for c in range(3)) for r in range(3))


def normalize(v):
    l = math.sqrt(sum(c * c for c in v)) or 1.0
    return tuple(c / l for c in v)


def f16(v):
    """The engine's 16-bit float: sign, 6 exponent bits (bias 31), 9 mantissa bits."""
    sign = 0x8000 if v < 0 else 0
    v = abs(v)
    if not v > 0:
        return sign
    m, e = math.frexp(v)
    mm = round((m * 2 - 1) * 512)
    e += 30
    if mm == 512:
        mm, e = 0, e + 1
    if e < 0:
        return sign
    if e > 63:
        return sign | 0x7FFF
    return sign | e << 9 | mm


def bgr555(rgb, shade):
    r, g, b = (min(31, int(c * shade / 255.0 * 31 + 0.5)) for c in rgb)
    return r | g << 5 | b << 10


def main():
    src = sys.argv[1] if len(sys.argv) > 1 else "assets/models/vritxy.glb"
    out = sys.argv[2] if len(sys.argv) > 2 else "tests/vflash_model.h"
    doc, blob = read_glb(src)
    meshes = []  # (kind, [(p0, p1, p2) world positions], [normals], color) per part
    triangles = []

    pngs = {}
    for node in doc["nodes"]:
        mesh = doc["meshes"][node["mesh"]]
        prim = mesh["primitives"][0]
        pos = accessor(doc, blob, prim["attributes"]["POSITION"])
        nor = accessor(doc, blob, prim["attributes"]["NORMAL"])
        uv = accessor(doc, blob, prim["attributes"]["TEXCOORD_0"])
        idx = accessor(doc, blob, prim["indices"])
        mat = doc["materials"][prim["material"]]
        tex = mat.get("pbrMetallicRoughness", {}).get("baseColorTexture")
        name = node["name"]
        if tex is None:
            color = BODY
            for i in range(0, len(idx), 3):
                tri = [idx[i], idx[i + 1], idx[i + 2]]
                triangles.append(([transform(node, pos[k]) for k in tri],
                                  [normalize(rotate_only(node, nor[k])) for k in tri], color))
            continue
        # a textured quad: rebuild what it draws from the texture's alpha
        image_index = doc["textures"][tex["index"]]["source"]
        image = doc["images"][image_index]
        if image["mimeType"] != "image/png":
            image = next(im for im in doc["images"] if im["name"] == image["name"] and im["mimeType"] == "image/png")
        view = doc["bufferViews"][image["bufferView"]]
        w, h, rows = png_pixels(blob[view.get("byteOffset", 0):view.get("byteOffset", 0) + view["byteLength"]])
        u0, u1 = min(c[0] for c in uv), max(c[0] for c in uv)
        v0, v1 = min(c[1] for c in uv), max(c[1] for c in uv)
        lo = [min(p[i] for p in pos) for i in range(3)]
        hi = [max(p[i] for p in pos) for i in range(3)]
        # which of x / z the u and v coordinates run along, and the sign
        corners = sorted(zip(pos, uv), key=lambda pu: (pu[1][0], pu[1][1]))
        (pa, ua), (pb, ub), (pc, uc), (pd, ud) = corners  # (u0,v0) (u0,v1) (u1,v0) (u1,v1)
        def local(u, v):
            fu = (u - u0) / (u1 - u0)
            fv = (v - v0) / (v1 - v0)
            return tuple(pa[i] + (pc[i] - pa[i]) * fu + (pb[i] - pa[i]) * fv for i in range(3))
        if "mouth" in name:
            # a strip along the dark curve: per column the first and last dark pixel
            strip = []
            for x in range(w):
                ys = [y for y in range(h) if rows[y][x][3] > 128 and sum(rows[y][x][:3]) < 384]
                if ys:
                    strip.append((x, min(ys), max(ys) + 1))
            for a, b in zip(strip, strip[1:]):
                pts = [local((a[0] + 0.5) / w, a[1] / h), local((a[0] + 0.5) / w, a[2] / h),
                       local((b[0] + 0.5) / w, b[1] / h), local((b[0] + 0.5) / w, b[2] / h)]
                pts[2] = local((b[0] + 0.5) / w, b[1] / h)
                pts[3] = local((b[0] + 0.5) / w, b[2] / h)
                for tri in ((0, 1, 2), (2, 1, 3)):
                    triangles.append(([transform(node, pts[k]) for k in tri],
                                      [normalize(rotate_only(node, (0, 1, 0)))] * 3, BLACK))
        else:
            # a disc inscribed in the quad
            cx = (lo[0] + hi[0]) / 2
            cz = (lo[2] + hi[2]) / 2
            rx, rz = (hi[0] - lo[0]) / 2 * 0.98, (hi[2] - lo[2]) / 2 * 0.98
            ring = [(cx + rx * math.cos(a * math.tau / 20), 0.0, cz + rz * math.sin(a * math.tau / 20)) for a in range(20)]
            for a in range(20):
                tri = [(cx, 0.0, cz), ring[a], ring[(a + 1) % 20]]
                triangles.append(([transform(node, p) for p in tri],
                                  [normalize(rotate_only(node, (0, 1, 0)))] * 3, BLACK))

    # decals (pupils, mouth) were sunk a hair under the surface they sit on: lift them toward the viewer
    allp = [p for tri in triangles for p in tri[0]]
    mins = [min(p[i] for p in allp) for i in range(3)]
    maxs = [max(p[i] for p in allp) for i in range(3)]
    centre = [(mins[i] + maxs[i]) / 2 for i in range(3)]
    scale = MODEL_SIZE / max(maxs[0] - mins[0], maxs[1] - mins[1])
    front = max(p[2] for tri in triangles if tri[2] == BODY for p in tri[0])
    lift = 0.0006
    words = []
    count = 0
    for pts, nors, color in triangles:
        for p, n in zip(pts, nors):
            z = p[2]
            if color == BLACK:
                z = max(z, front) + lift
            x = (p[0] - centre[0]) * scale
            y = (p[1] - centre[1]) * scale
            z = -(z - centre[2]) * scale  # the engine looks down +z, the file down -z
            lam = abs(sum(a * b for a, b in zip(n, LIGHT)))  # both faces lit: the back shows too
            shade = 0.72 + 0.28 * lam
            words += [f16(y) << 16 | f16(x), f16(z), bgr555(color, shade)]
            count += 1
    with open(out, "w") as f:
        f.write("// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos\n// SPDX-License-Identifier: GPL-3.0+\n\n")
        f.write("/* Made by tools/glb_to_vflash.py from assets/models/vritxy.glb. Do not edit. */\n")
        f.write("#ifndef VFLASH_MODEL_H\n#define VFLASH_MODEL_H\n\n#include <stdint.h>\n\n")
        f.write("#define VFLASH_MODEL_VERTICES %d\n\n" % count)
        f.write("/* x|y and z as engine floats, then a BGR555 colour; every 3 vertices one triangle */\n")
        f.write("static const uint32_t vflash_model[%d] = {\n" % len(words))
        for i in range(0, len(words), 6):
            f.write("\t" + ", ".join("0x%08X" % w for w in words[i:i + 6]) + ",\n")
        f.write("};\n\n#endif\n")
    print("%d triangles, %d words -> %s" % (count // 3, len(words), out))


if __name__ == "__main__":
    main()
