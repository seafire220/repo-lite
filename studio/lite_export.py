#!/usr/bin/env python3
"""Make Lite's puppet file (.lpup) from an Inochi2D puppet (.inp or .inx): Character Studio Lite's exporter.

    lite_export.py PUPPET.inp OUT.lpup [--exact] [--density 2.0]

Lite, the budget tier (an ESP32-P4 board), draws the character in software on a microcontroller. It plays the
same kind of puppet as Standard (the main project, seafire220/repo): one Character Studio rigged from a picture,
or one a person rigged themselves, with the same parts, settings (one axis or two), masks, blend modes, tints,
composites, drawing order and hair physics, worked out by the same rules as Standard's renderer (inochi.py), so
a character looks and moves alike on both. Only the way it is stored changes, so the chip can use the file where
it lies in memory:

* each part's picture is cut down to the area its mesh uses, its colours multiplied by its opacity
  (premultiplied), and stored in 8 bits per pixel with a palette of 256 colours when that looks the same as the
  original (otherwise in 16-bit colour with an 8-bit opacity); --exact keeps 32 bits per pixel;
* each part's movements are stored as whole-number offsets (int16) with a scale per movement, a fraction of a
  hundredth of a pixel from the original;
* every value bound to a setting is a list with one entry per key (x keys by y keys, x first).

What Standard's renderer cannot play, this refuses with the same reason (inochi.PuppetError); what it leaves
out, this leaves out and lists in the report ("left_out"). The puppet it reads is not changed. The format is
described in docs/02-puppet-format.md; Lite's renderer reads it. read() reads one back, and LitePuppet works out
its parts' positions and drawing order the way Lite does, for the checks below and Lite's tests.
"""
import argparse
import io
import json
import math
import os
import struct
import sys

import numpy as np
from PIL import Image

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import inochi  # noqa: E402  (Character Studio Lite's reader: Standard's rules)

MAGIC = b"LPUP"
VERSION = 2
HEADER = struct.Struct("<4sIII")       # magic, version, index bytes, data bytes
ALIGN = 16                             # the index and the data start on 16-byte boundaries; pictures too
PAD = 2                                # texels kept around the area a mesh samples
DENSITY = 2.0                          # most texels per puppet unit kept (the studio's pictures have 0.4 to 1.4)
MAX_TEXELS = 4_000_000                 # all parts' pictures together, at most (about 4 MB in 8 bits)
PALETTE_PSNR = 40.0                    # dB: a part's picture goes in 256 colours when it is this close
PALETTE_COLOURS = 256                  # including the transparent one
KMEANS_ROUNDS = 8                      # rounds fitting the palette to the picture
KMEANS_SAMPLE = 60000                  # visible texels it is fitted to, at most
MAX_POINTS = 65535                     # per part: triangles index points with 16 bits
KINDS = {"transform.t.x": "tx", "transform.t.y": "ty", "transform.r.x": "rx", "transform.r.y": "ry",
         "transform.r.z": "rz", "transform.s.x": "sx", "transform.s.y": "sy", "zSort": "z"}
MODELS = {"Pendulum": "rigid", "SpringPendulum": "spring"}
MAPS = {"AngleLength": "angle_length", "LengthAngle": "length_angle", "XY": "xy", "YX": "yx"}
BLENDS = {"Normal": "normal", "Multiply": "multiply", "ColorDodge": "color_dodge", "LinearDodge": "linear_dodge",
          "Screen": "screen", "ClipToLower": "clip_to_lower", "SliceFromLower": "slice_from_lower"}
CHECK_POSES = 200


class Blob:
    """The data block: arrays appended one after another, each on a boundary."""

    def __init__(self):
        self.chunks = []
        self.size = 0

    def add(self, data, align=4):
        pad = (-self.size) % align
        if pad:
            self.chunks.append(b"\0" * pad)
            self.size += pad
        at = self.size
        self.chunks.append(bytes(data))
        self.size += len(data)
        return at

    def bytes(self):
        out = b"".join(self.chunks)
        return out + b"\0" * ((-len(out)) % ALIGN)


# --------------------------------------------------------------------------------------------------
# Pictures
# --------------------------------------------------------------------------------------------------

def premultiplied(rgba):
    """uint8 RGBA (straight) to uint8 RGBA with the colours multiplied by the opacity, rounded."""
    out = rgba.astype(np.uint32)
    out[..., :3] = (out[..., :3] * out[..., 3:4] + 127) // 255
    return out.astype(np.uint8)


def psnr(a, b, where):
    if not where.any():
        return float("inf")
    error = (a.astype(float) - b.astype(float))[where]
    mse = float((error ** 2).mean())
    return float("inf") if mse == 0 else 10.0 * math.log10(255.0 ** 2 / mse)


def nearest(pixels, centres):
    """For each pixel (N x 4, float), the index of the nearest centre (K x 4)."""
    out = np.empty(len(pixels), np.int64)
    sizes = (centres * centres).sum(1)
    for start in range(0, len(pixels), 65536):
        chunk = pixels[start:start + 65536]
        out[start:start + 65536] = (sizes[None, :] - 2.0 * chunk @ centres.T).argmin(1)
    return out


def palette_of(rgba, seed=3):
    """256 colours for a premultiplied picture: entry 0 is transparent (every transparent texel uses it); the
    others are fitted to the visible texels (PIL's octree to start, then rounds of k-means on a sample).
    Returns (palette uint8 K x 4, indices uint8 like the picture)."""
    shown = rgba[..., 3] > 0
    indices = np.zeros(rgba.shape[:2], np.uint8)
    pixels = rgba[shown]
    if not len(pixels):
        return np.zeros((1, 4), np.uint8), indices
    start = Image.fromarray(pixels[None], "RGBA").quantize(colors=PALETTE_COLOURS - 1,
                                                           method=Image.Quantize.FASTOCTREE,
                                                           dither=Image.Dither.NONE)
    used = np.unique(np.asarray(start))
    centres = np.array(start.getpalette("RGBA"), np.float64).reshape(-1, 4)[used]
    values = pixels.astype(np.float64)
    sample = values
    if len(values) > KMEANS_SAMPLE:
        sample = values[np.random.default_rng(seed).choice(len(values), KMEANS_SAMPLE, replace=False)]
    for _ in range(KMEANS_ROUNDS):
        owner = nearest(sample, centres)
        sums = np.zeros_like(centres)
        np.add.at(sums, owner, sample)
        counts = np.bincount(owner, minlength=len(centres))
        moved = counts > 0
        centres[moved] = sums[moved] / counts[moved, None]
    palette = np.clip(np.round(centres), 0, 255).astype(np.uint8)
    palette[:, :3] = np.minimum(palette[:, :3], palette[:, 3:4])     # premultiplied: no colour above the opacity
    indices[shown] = 1 + nearest(values, palette.astype(np.float64))
    return np.vstack([np.zeros((1, 4), np.uint8), palette]), indices


def to_565(rgba):
    """Premultiplied RGBA -> 16-bit colour (5-6-5), never brighter than the opacity once widened again."""
    out = []
    for channel, bits in ((0, 5), (1, 6), (2, 5)):
        top = (1 << bits) - 1
        value = rgba[..., channel].astype(np.int32)
        code = (value * top + 127) // 255
        code = np.where(widen(code, bits) > rgba[..., 3], code - 1, code).clip(0, top)
        out.append(code)
    return (out[0] << 11 | out[1] << 5 | out[2]).astype(np.uint16)


def widen(code, bits):
    """A 5- or 6-bit value to 8 bits by repeating its top bits, as Lite's renderer does."""
    code = np.asarray(code, np.int32)
    return (code << (8 - bits)) | (code >> (2 * bits - 8))


def from_565(colour, alpha):
    colour = colour.astype(np.int32)
    return np.stack([widen(colour >> 11 & 31, 5), widen(colour >> 5 & 63, 6), widen(colour & 31, 5), alpha],
                    -1).astype(np.uint8)


def encode_picture(rgba, exact=False):
    """A premultiplied RGBA picture -> (encoding, planes: list of bytes, palette bytes or None, report)."""
    shown = rgba[..., 3] > 0
    if exact:
        return "rgba8", [rgba.tobytes()], None, {"psnr": 99.0}
    palette, indices = palette_of(rgba)
    quality = psnr(palette[indices], rgba, shown)
    if quality >= PALETTE_PSNR:
        return "p8", [indices.tobytes()], palette.tobytes(), {"psnr": round(min(quality, 99.0), 1)}
    colour = to_565(rgba)
    return ("rgb565a8", [colour.astype("<u2").tobytes(), rgba[..., 3].tobytes()], None,
            {"psnr": round(min(psnr(from_565(colour, rgba[..., 3]), rgba, shown), 99.0), 1)})


def decode_picture(entry, data):
    """The premultiplied RGBA picture an index entry describes (uint8, height x width x 4)."""
    w, h = entry["width"], entry["height"]
    if entry["encoding"] == "rgba8":
        return np.frombuffer(data, np.uint8, w * h * 4, entry["at"]).reshape(h, w, 4).copy()
    if entry["encoding"] == "p8":
        indices = np.frombuffer(data, np.uint8, w * h, entry["at"]).reshape(h, w)
        palette = np.frombuffer(data, np.uint8, entry["colours"] * 4, entry["palette"]).reshape(-1, 4)
        if indices.max(initial=0) >= len(palette):
            raise ValueError("a picture uses a colour its palette does not have")
        return palette[indices]
    if entry["encoding"] == "rgb565a8":
        colour = np.frombuffer(data, "<u2", w * h, entry["at"]).reshape(h, w)
        alpha = np.frombuffer(data, np.uint8, w * h, entry["alpha"]).reshape(h, w)
        return from_565(colour, alpha)
    raise ValueError("unknown picture encoding %r" % entry["encoding"])


def crop_box(uvs, width, height):
    """The texels a mesh samples, with PAD around them: (x0, y0, x1, y1), x1 and y1 exclusive."""
    lo = np.floor(uvs.min(0) * (width, height)).astype(int) - PAD
    hi = np.ceil(uvs.max(0) * (width, height)).astype(int) + PAD
    x0, y0 = max(int(lo[0]), 0), max(int(lo[1]), 0)
    x1, y1 = min(int(hi[0]), width), min(int(hi[1]), height)
    if x1 <= x0 or y1 <= y0:
        raise ValueError("a part's mesh samples no part of its picture")
    return x0, y0, x1, y1


def density_of(part, box, scale_x, scale_y):
    """Texels per puppet unit of the part's cropped picture (the larger of across and down)."""
    extent = part.verts.max(0) - part.verts.min(0)
    uv_extent = (part.uvs.max(0) - part.uvs.min(0)) * (scale_x, scale_y)
    with np.errstate(divide="ignore", invalid="ignore"):
        ratio = np.where(extent > 1e-6, uv_extent / np.maximum(extent, 1e-6), 0.0)
    return float(ratio.max())


# --------------------------------------------------------------------------------------------------
# Writing
# --------------------------------------------------------------------------------------------------

def flat(grid):
    """A binding's grid of values (x keys by y keys) as one list, x first."""
    return [float(v) for v in np.asarray(grid, float).reshape(-1)]


def drawn_style(node):
    """The blend mode, tints and masks a part or composite is drawn with, beyond plain drawing."""
    out = {}
    if node.blend != "Normal":
        out["blend"] = BLENDS[node.blend]
    if node.tint != [1.0, 1.0, 1.0]:
        out["tint"] = node.tint
    if node.screen != [0.0, 0.0, 0.0]:
        out["screen"] = node.screen
    return out


def export(inp_bytes, name=None, exact=False, density=DENSITY, check=True):
    """Puppet bytes -> (.lpup bytes, report). Raises inochi.PuppetError for a puppet Standard cannot play."""
    puppet = inochi.Puppet(inp_bytes)
    blob = Blob()

    params = []
    for p in puppet.params:
        entry = {"name": p.name, "min": p.lo[0], "max": p.hi[0], "default": p.default[0], "keys": p.axes[0]}
        if p.vec2:
            entry["y"] = {"min": p.lo[1], "max": p.hi[1], "default": p.default[1], "keys": p.axes[1]}
        params.append(entry)
    param_index = {p.uuid: i for i, p in enumerate(puppet.params)}
    bindings = {}                                          # node index -> [(param index, binding)]
    for p in puppet.params:
        for b in p.bindings:
            bindings.setdefault(b.node.index, []).append((param_index[p.uuid], b))

    def binding_entry(i, b, values):
        entry = {"param": i, "values": flat(values)}
        if b.nearest:
            entry["nearest"] = True
        return entry

    nodes = []
    for node in puppet.nodes:
        entry = {"name": node.name, "parent": node.parent.index if node.parent else -1,
                 "trans": node.trans.tolist(), "rot": node.rot.tolist(), "scale": node.scale.tolist(),
                 "z": node.zsort}
        if node.lock:
            entry["lock"] = True
        moves = [dict(binding_entry(i, b, b.values), kind=KINDS[b.kind])
                 for i, b in bindings.get(node.index, []) if b.kind in KINDS]
        if moves:
            entry["moves"] = moves
        nodes.append(entry)

    part_number = {node.index: k for k, node in enumerate(puppet.parts)}

    def masks_of(node):
        if not node.masks or (node.parent is not None and node.parent.type == "Composite" and node.type == "Part"):
            return None
        return {"threshold": node.threshold,
                "by": [{"part": part_number[puppet.by_uuid[source].index], "dodge": mode == "DodgeMask"}
                       for source, mode in node.masks]}

    def fades_of(node):
        return [binding_entry(i, b, b.values) for i, b in bindings.get(node.index, []) if b.kind == "opacity"]

    # Pictures: each part's own crop of its picture, scaled down only past the density allowed.
    sources = {}
    crops = []
    for part in puppet.parts:
        if part.texture not in sources:
            sources[part.texture] = premultiplied(puppet.texture(part.texture))
        source = sources[part.texture]
        height, width = source.shape[:2]
        if not len(part.verts) or not part.indices:
            crops.append((part, source, None, 1.0))
            continue
        box = crop_box(part.uvs, width, height)
        crops.append((part, source, box, density_of(part, box, width, height)))
    total = sum((b[2] - b[0]) * (b[3] - b[1]) * min(1.0, density / max(d, 1e-9)) ** 2
                for _, _, b, d in crops if b is not None)
    shrink_all = min(1.0, math.sqrt(MAX_TEXELS / total)) if total > 0 else 1.0

    textures, parts, texel_total, qualities = [], [], 0, []
    for part, source, box, part_density in crops:
        height, width = source.shape[:2]
        if len(part.verts) > MAX_POINTS:
            raise ValueError("part %s has more than %d points" % (part.name, MAX_POINTS))
        if box is None:                                   # nothing to draw: one transparent texel
            box, part_density = (0, 0, 1, 1), 1.0
            crop = np.zeros((1, 1, 4), np.uint8)
        else:
            x0, y0, x1, y1 = box
            factor = min(1.0, density / max(part_density, 1e-9)) * shrink_all
            crop = source[y0:y1, x0:x1]
            if factor < 0.999:
                size = (max(1, round((x1 - x0) * factor)), max(1, round((y1 - y0) * factor)))
                # PIL's "RGBa" is premultiplied RGBA, so resizing does not darken the edges.
                crop = np.asarray(Image.frombytes("RGBa", (x1 - x0, y1 - y0), crop.tobytes()).resize(size, Image.LANCZOS))
                crop = crop.copy()
                crop[..., :3] = np.minimum(crop[..., :3], crop[..., 3:4])
        x0, y0, x1, y1 = box
        encoding, planes, palette, quality = encode_picture(np.ascontiguousarray(crop), exact)
        entry = {"width": int(crop.shape[1]), "height": int(crop.shape[0]), "encoding": encoding,
                 "at": blob.add(planes[0], ALIGN)}
        if encoding == "rgb565a8":
            entry["alpha"] = blob.add(planes[1], ALIGN)
        if palette is not None:
            entry["palette"] = blob.add(palette, ALIGN)
            entry["colours"] = len(palette) // 4
        textures.append(entry)
        texel_total += entry["width"] * entry["height"]
        qualities.append(quality["psnr"])
        # Texture positions in the crop: the same place in the picture, whatever size the crop is stored at.
        uvs = (part.uvs * (width, height) - (x0, y0)) / (x1 - x0, y1 - y0) if len(part.uvs) else part.uvs

        record = {"name": part.name, "node": part.index, "texture": len(textures) - 1,
                  "opacity": part.opacity, "points": len(part.verts),
                  "at": blob.add(np.asarray(part.verts, "<f4").tobytes()),
                  "uvs": blob.add(np.asarray(uvs, "<f4").tobytes()),
                  "triangles": len(part.indices) // 3,
                  "indices": blob.add(np.asarray(part.indices[:len(part.indices) // 3 * 3], "<u2").tobytes())}
        deforms = []
        for i, b in bindings.get(part.index, []):
            if b.kind != "deform":
                continue
            keys = b.values.reshape(-1, len(part.verts), 2)
            peak = float(np.abs(keys).max()) if keys.size else 0.0
            if peak < 1e-6:
                continue                     # moves nothing
            scale = peak / 32767.0
            at = []
            for key in keys:
                if float(np.abs(key).max()) < 1e-9:
                    at.append(-1)            # this key does not move the part: nothing stored
                else:
                    at.append(blob.add(np.round(key / scale).astype("<i2").tobytes()))
            deform = {"param": i, "scale": scale, "keys": at}
            if b.nearest:
                deform["nearest"] = True
            deforms.append(deform)
        if deforms:
            record["deforms"] = deforms
        fades = fades_of(part)
        if fades:
            record["fades"] = fades
        record.update(drawn_style(part))
        masks = masks_of(part)
        if masks:
            record["masks"] = masks
        parts.append(record)

    composites = []
    for node in puppet.nodes:
        if node.type != "Composite":
            continue
        entry = {"name": node.name, "node": node.index, "opacity": node.opacity,
                 "parts": [part_number[c.index] for c in puppet.composite_parts[node.index]]}
        fades = fades_of(node)
        if fades:
            entry["fades"] = fades
        entry.update(drawn_style(node))
        masks = masks_of(node)
        if masks:
            entry["masks"] = masks
        composites.append(entry)
    composite_number = {c["node"]: k for k, c in enumerate(composites)}
    draw = [{"part": part_number[n.index]} if n.type == "Part" else {"composite": composite_number[n.index]}
            for n in puppet.roots]

    pendulums = []
    for node, param in puppet.pendulums:
        raw = node.raw
        pendulums.append({"node": node.index, "param": param_index[param.uuid],
                          "model": MODELS[raw["model_type"]], "map": MAPS[raw["map_mode"]],
                          "gravity": float(raw.get("gravity", 1.0)), "length": float(raw.get("length", 100.0)),
                          "frequency": float(raw.get("frequency", 1.0)),
                          "angle_damping": float(raw.get("angle_damping", 0.5)),
                          "length_damping": float(raw.get("length_damping", 0.5)),
                          "output_scale": [float(v) for v in raw.get("output_scale", [1.0, 1.0])],
                          "local_only": bool(raw.get("local_only", False))})
    pendulums.sort(key=lambda p: p["node"])

    rest = puppet.frame()
    shown = [rest.points(p) for p in puppet.parts if len(p.verts)]
    every = np.vstack(shown) if shown else np.zeros((1, 2))
    # The face, for framing the head (the stage's shots) as Standard's stage finds it: the part Character Studio
    # names "face_base" (its stage/src/puppet_info.rs). None on a puppet without one.
    faces = [rest.points(p) for p in puppet.parts if len(p.verts) and p.name.endswith("face_base")]
    physics = puppet.physics_world
    index = {"format": VERSION, "name": name or puppet.name,
             "bounds": [float(v) for v in np.concatenate([every.min(0), every.max(0)])],
             "physics": {"pixels_per_meter": float(physics.get("pixelsPerMeter", 1000.0)),
                         "gravity": float(physics.get("gravity", 9.8))},
             "params": params, "nodes": nodes, "parts": parts, "composites": composites, "draw": draw,
             "pendulums": pendulums, "textures": textures}
    if faces:
        face = np.vstack(faces)
        index["face"] = [float(v) for v in np.concatenate([face.min(0), face.max(0)])]
    out = pack(index, blob.bytes())
    report = {"parts": len(parts), "points": int(sum(p["points"] for p in parts)),
              "triangles": int(sum(p["triangles"] for p in parts)), "pendulums": len(pendulums),
              "composites": len(composites), "masked": sum(1 for p in parts + composites if "masks" in p),
              "two_axis_settings": sum(1 for p in params if "y" in p),
              "texels": int(texel_total), "bytes": len(out),
              "encodings": {e: sum(t["encoding"] == e for t in textures) for e in ("p8", "rgb565a8", "rgba8")},
              "worst_picture_psnr": min(qualities) if qualities else None,
              "left_out": puppet.left_out}
    if check:
        report["check"] = compare(puppet, LitePuppet(out))
    return out, report


def pack(index, data):
    text = json.dumps(index, separators=(",", ":"), ensure_ascii=False).encode("utf-8")
    text += b" " * ((-(HEADER.size + len(text))) % ALIGN)
    return HEADER.pack(MAGIC, VERSION, len(text), len(data)) + text + data


def read(data):
    """(index, data block) of .lpup bytes. Raises ValueError if the file is not one or is cut short."""
    if len(data) < HEADER.size:
        raise ValueError("not a Lite puppet: too short")
    magic, version, index_bytes, data_bytes = HEADER.unpack_from(data)
    if magic != MAGIC:
        raise ValueError("not a Lite puppet")
    if version != VERSION:
        raise ValueError("Lite puppet format %d; this reads format %d" % (version, VERSION))
    if HEADER.size + index_bytes + data_bytes != len(data) or (HEADER.size + index_bytes) % ALIGN:
        raise ValueError("the Lite puppet is damaged: its sizes do not add up")
    index = json.loads(data[HEADER.size:HEADER.size + index_bytes])
    return index, data[HEADER.size + index_bytes:]


# --------------------------------------------------------------------------------------------------
# Playing one back: what Lite's stage does, for checks
# --------------------------------------------------------------------------------------------------

def pair(param, value):
    """A setting's value as (x, y): a number is x, with y at its default."""
    if isinstance(value, (list, tuple)):
        return float(value[0]), float(value[1]) if len(value) > 1 else 0.0
    return float(value), float(param["y"]["default"]) if "y" in param else 0.0


def cells(param, value):
    """Where a value lies among the setting's keys, per axis (inochi.axis_cell)."""
    x, y = pair(param, value)
    out = [inochi.axis_cell(param["keys"], param["min"], param["max"], x)]
    yaxis = param.get("y")
    out.append(inochi.axis_cell(yaxis["keys"], yaxis["min"], yaxis["max"], y) if yaxis else (0, 0, 0.0, 0.0, 0.0))
    return out


def blend(param, values, value, nearest=False):
    """A value bound to a setting (one per key, x keys by y keys), at the setting's value."""
    (x0, x1, tx, bx, ex), (y0, y1, ty, by, ey) = cells(param, value)
    ny = len(param["y"]["keys"]) if "y" in param else 1

    def at(x, y):
        return values[x * ny + y]

    def along_x(y):
        return inochi.interpolate(tx, bx, ex, at(x0, y), at(x1, y), nearest)
    return inochi.interpolate(ty, by, ey, along_x(y0), along_x(y1), nearest)


class LitePuppet:
    """A .lpup file, read back, worked out at given settings as Lite's stage works it out."""

    def __init__(self, data):
        self.index, self.data = read(data)
        self.params = self.index["params"]
        self.by_name = {p["name"]: i for i, p in enumerate(self.params)}
        self.nodes = self.index["nodes"]
        self.parts = self.index["parts"]
        self.composites = self.index.get("composites", [])

    def defaults(self):
        return {p["name"]: (p["default"], p["y"]["default"]) if "y" in p else p["default"] for p in self.params}

    def value(self, values, i):
        p = self.params[i]
        return values.get(p["name"], (p["default"], p["y"]["default"]) if "y" in p else p["default"])

    def bound(self, entry, values):
        return float(blend(self.params[entry["param"]], entry["values"], self.value(values, entry["param"]),
                           entry.get("nearest", False)))

    def array(self, at, count, dtype, width=2):
        return np.frombuffer(self.data, dtype, count * width, at).reshape(count, width).astype(float)

    def placement(self, node, values):
        """A node's own (translation, rotation, scale, zsort) at the settings."""
        trans, rot, scale = np.array(node["trans"], float), np.array(node["rot"], float), np.array(node["scale"], float)
        z = float(node.get("z", 0.0))
        for move in node.get("moves", []):
            v = self.bound(move, values)
            kind = move["kind"]
            if kind == "z":
                z += v
            elif kind[0] == "t":
                trans["xyz".index(kind[1])] += v
            elif kind[0] == "r":
                rot["xyz".index(kind[1])] += v
            else:
                scale["xyz".index(kind[1])] *= v
        return trans, rot, scale, z

    def matrices(self, values, with_order=False):
        """Each node's transform on the canvas (4x4), parents (or the root, for a node locked to it) first; with
        with_order, each node's place in the drawing order too."""
        out, order = [], []
        for node in self.nodes:
            trans, rot, scale, z = self.placement(node, values)
            own = inochi.translate(trans) @ inochi.rotation(rot) @ np.diag([scale[0], scale[1], 1.0, 1.0])
            if node["parent"] < 0:
                out.append(own)
                order.append(z)
            else:
                base = 0 if node.get("lock") else node["parent"]
                out.append(out[base] @ own)
                order.append(z + order[base])
        return (out, order) if with_order else out

    def points(self, part, values):
        """The part's points in its own node's units, moved by its settings."""
        points = self.array(part["at"], part["points"], "<f4")
        for deform in part.get("deforms", []):
            param = self.params[deform["param"]]
            keys = deform["keys"]
            ny = len(param["y"]["keys"]) if "y" in param else 1
            (x0, x1, tx, bx, ex), (y0, y1, ty, by, ey) = cells(param, self.value(values, deform["param"]))
            nearest = deform.get("nearest", False)

            def key(x, y):
                at = keys[x * ny + y]
                return np.zeros((part["points"], 2)) if at < 0 else deform["scale"] * self.array(at, part["points"], "<i2")

            def along_x(y):
                return inochi.interpolate(tx, bx, ex, key(x0, y), key(x1, y), nearest)
            points = points + inochi.interpolate(ty, by, ey, along_x(y0), along_x(y1), nearest)
        return points

    def world(self, part, values, matrices=None):
        matrices = matrices if matrices is not None else self.matrices(values)
        return inochi.apply(matrices[part["node"]], self.points(part, values))

    def opacity(self, entry, values):
        factor = entry["opacity"]
        for fade in entry.get("fades", []):
            factor *= self.bound(fade, values)
        return factor

    def order(self, values):
        """The drawing order at the settings: [("part", i) or ("composite", j, [its parts in order])], back to front."""
        _, z = self.matrices(values, with_order=True)

        def place(item):
            node = self.parts[item["part"]]["node"] if "part" in item else self.composites[item["composite"]]["node"]
            return -z[node]
        out = []
        for item in sorted(self.index["draw"], key=place):
            if "part" in item:
                out.append(("part", item["part"]))
            else:
                c = self.composites[item["composite"]]
                inside = sorted(c["parts"], key=lambda k: -z[self.parts[k]["node"]])
                out.append(("composite", item["composite"], inside))
        return out

    def picture(self, part):
        return decode_picture(self.index["textures"][part["texture"]], self.data)


class Physics:
    """The hair physics, worked out the way Inox2D does it (its rigid and spring pendulums, in Runge-Kutta steps of
    at most 0.01 s, each pendulum's output replacing its setting's value): the reference Lite's stage is checked
    against. step() returns the settings the pendulums set, by name (a pair for a two-axis setting)."""

    STEP = 0.01

    def __init__(self, lite):
        self.lite = lite
        world = lite.index["physics"]
        self.ppm, self.gravity = world["pixels_per_meter"], world["gravity"]
        self.pendulums = lite.index["pendulums"]
        # Inox2D starts every pendulum with its bob at the canvas origin, still.
        self.state = [{"bob": np.zeros(2), "theta": 0.0, "omega": 0.0, "velocity": np.zeros(2)}
                      for _ in self.pendulums]

    def anchor(self, pendulum, values, matrices):
        if pendulum["local_only"]:
            trans = self.lite.placement(self.lite.nodes[pendulum["node"]], values)[0]
            return trans[:2].copy()
        return matrices[pendulum["node"]][:2, 3].copy()

    def step(self, values, dt):
        if dt <= 0:
            return {}
        matrices = self.lite.matrices(values)
        out = {}
        for pendulum, state in zip(self.pendulums, self.state):
            anchor = self.anchor(pendulum, values, matrices)
            left = min(dt, 10.0)
            while left > 0:
                h = min(left, self.STEP)
                if pendulum["model"] == "rigid":
                    self._rigid(pendulum, state, anchor, h)
                else:
                    self._spring(pendulum, state, anchor, h)
                left -= self.STEP
            value = self.output(pendulum, state, anchor, matrices[pendulum["node"]])
            param = self.lite.params[pendulum["param"]]
            out[param["name"]] = (float(value[0]), float(value[1])) if "y" in param else float(value[0])
        return out

    def _g(self, pendulum):
        return pendulum["gravity"] * self.ppm * self.gravity

    def _rigid(self, p, state, anchor, h):
        offset = state["bob"] - anchor
        state["theta"] = math.atan2(-offset[0], offset[1])
        g, r = self._g(p), p["length"]

        def derivative(theta, omega):
            return omega, -(g / r) * math.sin(theta) - omega * p["angle_damping"] * 2.0 * math.sqrt(g / r)
        state["theta"], state["omega"] = runge_kutta((state["theta"], state["omega"]), derivative, h)
        state["bob"] = anchor + np.array([-math.sin(state["theta"]), math.cos(state["theta"])]) * r

    def _spring(self, p, state, anchor, h):
        g = self._g(p)
        k_root = p["frequency"] * 2.0 * math.pi
        k = k_root ** 2
        rest = p["length"] - g / k
        damp_angle, damp_length = 2.0 * math.sqrt(g / p["length"]), 2.0 * k_root

        def derivative(x, y, vx, vy):
            off = np.array([x, y]) - anchor
            with np.errstate(invalid="ignore", divide="ignore"):
                norm = off / np.sqrt(off @ off)
            dist = float(np.sqrt(off @ off))
            force = np.array([0.0, g]) - norm * (dist - rest) * k
            rot = np.array([vx * norm[1] + vy * norm[0], vy * norm[1] - vx * norm[0]])
            dd_rot = -np.array([rot[0] * p["angle_damping"] * damp_angle, rot[1] * p["length_damping"] * damp_length])
            # As Inox2D has it: the second terms use the velocity, not the damping.
            damping = np.array([dd_rot[0] * norm[1] - rot[1] * norm[0], dd_rot[1] * norm[1] + rot[0] * norm[0]])
            dd = force + damping
            return vx, vy, dd[0], dd[1]
        x, y, vx, vy = runge_kutta((*state["bob"], *state["velocity"]), derivative, h)
        state["bob"], state["velocity"] = np.array([x, y]), np.array([vx, vy])

    def output(self, p, state, anchor, matrix):
        bob = state["bob"]
        local = bob.copy() if p["local_only"] else (np.linalg.inv(matrix) @ np.array([bob[0], bob[1], 0.0, 1.0]))[:2]
        with np.errstate(invalid="ignore", divide="ignore"):
            angle = local / np.sqrt(local @ local)
            length = float(np.sqrt((bob - anchor) @ (bob - anchor))) / p["length"]
            if p["map"] in ("xy", "yx"):
                value = angle * length - np.array([0.0, 1.0])
                value[1] = -value[1]
                if p["map"] == "yx":
                    value = value[::-1]
            else:
                a = math.atan2(-angle[0], angle[1]) / math.pi
                value = np.array([a, length] if p["map"] == "angle_length" else [length, a])
        return value * np.array(p["output_scale"])


def runge_kutta(state, derivative, h):
    """One classical Runge-Kutta step, as Inox2D takes it: a step that goes non-finite is not taken."""
    current = np.array(state, float)
    with np.errstate(invalid="ignore", divide="ignore", over="ignore"):
        k1 = np.array(derivative(*current), float)
        k2 = np.array(derivative(*(current + h * k1 / 2.0)), float)
        k3 = np.array(derivative(*(current + h * k2 / 2.0)), float)
        k4 = np.array(derivative(*(current + h * k3)), float)
        out = current + h * (k1 + 2.0 * k2 + 2.0 * k3 + k4) / 6.0
    return tuple(out) if np.isfinite(out).all() else tuple(current)


def compare(puppet, lite, poses=CHECK_POSES, seed=11):
    """The largest difference between the puppet (Standard's rules, inochi.py) and the Lite copy at random
    settings: in where each part is, how opaque each part and composite is, and the drawing order."""
    worst_px, worst_opacity, orders = 0.0, 0.0, 0
    for values in puppet.random_settings(poses, seed):
        frame = puppet.frame(values)
        matrices = lite.matrices(values)
        for k, node in enumerate(puppet.parts):
            mine = lite.parts[k]
            if node.verts is not None and len(node.verts):
                worst_px = max(worst_px, float(np.abs(lite.world(mine, values, matrices) - frame.points(node)).max()))
            worst_opacity = max(worst_opacity, abs(lite.opacity(mine, values) - frame.opacity[node.index]))
        for c in lite.composites:
            worst_opacity = max(worst_opacity, abs(lite.opacity(c, values) - frame.opacity[c["node"]]))
        theirs = [(n.index, [c.index for c in inside]) for n, inside in frame.order()]
        mine = [(lite.parts[o[1]]["node"], []) if o[0] == "part"
                else (lite.composites[o[1]]["node"], [lite.parts[k]["node"] for k in o[2]]) for o in lite.order(values)]
        orders += theirs != mine
    return {"poses": poses, "max_px": round(worst_px, 4), "max_opacity": round(worst_opacity, 6),
            "order_differs": orders}


def main(argv):
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("puppet")
    parser.add_argument("out")
    parser.add_argument("--name")
    parser.add_argument("--exact", action="store_true", help="keep every picture in 32 bits per pixel")
    parser.add_argument("--density", type=float, default=DENSITY, help="most texels per puppet unit kept")
    args = parser.parse_args(argv[1:])
    with open(args.puppet, "rb") as f:
        try:
            data, report = export(f.read(), args.name, args.exact, args.density)
        except inochi.PuppetError as error:
            print("cannot make a Lite puppet: %s" % error, file=sys.stderr)
            return 1
    with open(args.out, "wb") as f:
        f.write(data)
    print(json.dumps(report, indent=1))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
