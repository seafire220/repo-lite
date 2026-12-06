"""Inochi2D puppets as Standard's renderer reads them: Character Studio Lite's reader, for any rigged puppet.

Standard (the main project) plays Inochi2D puppets with Inox2D, and Lite must show and move a puppet exactly as
Standard does. This reads a puppet file (.inp, or Inochi Creator's .inx) and works it out at given settings by
the same rules, written here from the format and from Standard's behaviour:

* the joints (nodes), each placed by its parent's place times its own (translate, rotate about x, then y, then
  z, scale), or by the root's for a node locked to the root;
* every setting (parameter), with one axis or two, bound to its nodes: moves (translation, rotation, scale), a
  part's points (deforms), a part's or a composite's opacity, and the drawing order (zSort), each blended
  between the keys either side of the setting's value along each axis (linearly, or to the nearest key);
* the drawing order: the parts and composites not inside a composite, by their place in the order (zsort plus
  their parents'), back to front, keeping the tree's order between equals; a composite's own parts likewise;
* masks (parts drawn only where other parts are, or are not), blend modes, tints and screen tints, composites
  (parts drawn together, then onto the picture as one);
* the hair physics (Inox2D's simple physics), as Lite's exporter describes it.

Where Standard's renderer refuses a puppet, so does this, with the same reason: node kinds other than plain
nodes, parts, composites and physics (a mesh group, for instance), physics on a setting it does not have or on
one another pendulum drives too, a composite inside a composite or used as a mask. What Standard leaves out, this
leaves out too, and says so: a binding of a kind it does not know or with an interpolation other than linear and
nearest (cubic, for instance) moves nothing; masks on a composite's own parts are not drawn. Where Standard does
something Inochi Creator does not, this follows Standard: parts switched off ("enabled": false) are drawn.
"""
import io
import json
import math
import struct

import numpy as np
from PIL import Image

MAGIC = b"TRNSRTS\0"
TEXTURE_SECTION = b"TEX_SECT"
SUPPORTED = ("Node", "Part", "Composite", "SimplePhysics")
TRANSFORM_KINDS = ("transform.t.x", "transform.t.y", "transform.r.x", "transform.r.y", "transform.r.z",
                   "transform.s.x", "transform.s.y")
KINDS = TRANSFORM_KINDS + ("zSort", "deform", "opacity")
MODES = ("Linear", "Nearest")
BLENDS = ("Normal", "Multiply", "ColorDodge", "LinearDodge", "Screen", "ClipToLower", "SliceFromLower")
MODELS = ("Pendulum", "SpringPendulum")
MAPS = ("AngleLength", "LengthAngle", "XY", "YX")


class PuppetError(ValueError):
    """The puppet cannot be played (as Standard cannot play it); the message says why in plain words."""


class Unreadable(ValueError):
    """A binding Standard's renderer cannot read, and so leaves out."""


def read_file(data):
    """(the puppet's JSON, its textures as [(encoding, bytes)]) from a .inp or .inx file's bytes."""
    if data[:8] != MAGIC:
        raise PuppetError("this is not an Inochi2D puppet file")
    length = struct.unpack(">I", data[8:12])[0]
    try:
        payload = json.loads(data[12:12 + length])
    except ValueError:
        raise PuppetError("the puppet file is damaged: its description is not readable")
    rest = data[12 + length:]
    textures = []
    if rest[:8] == TEXTURE_SECTION:
        count = struct.unpack(">I", rest[8:12])[0]
        at = 12
        for _ in range(count):
            size = struct.unpack(">I", rest[at:at + 4])[0]
            textures.append((rest[at + 4], rest[at + 5:at + 5 + size]))
            at += 5 + size
    return payload, textures


def glam_clamp(value, lo, hi):
    """A number kept within [lo, hi] as Standard's maths library does it: a value that is not a number becomes lo."""
    value = lo if math.isnan(value) else value
    return min(max(value, lo), hi)


class Param:
    """A setting: one axis or two, each with its range, default and key positions (shares of the range)."""

    def __init__(self, raw):
        self.uuid = raw["uuid"]
        self.name = raw["name"]
        self.vec2 = bool(raw.get("is_vec2", False))
        self.lo = [float(v) for v in raw["min"]][:2] + [0.0] * (2 - len(raw["min"]))
        self.hi = [float(v) for v in raw["max"]][:2] + [0.0] * (2 - len(raw["max"]))
        self.default = [float(v) for v in raw["defaults"]][:2] + [0.0] * (2 - len(raw["defaults"]))
        self.axes = [[float(v) for v in raw["axis_points"][0]], [float(v) for v in raw["axis_points"][1]]]
        for axis in self.axes:
            if not axis or any(b <= a for a, b in zip(axis, axis[1:])):
                raise PuppetError("setting %s: its key positions must increase" % self.name)
            if len(axis) > 1 and (abs(axis[0]) > 1e-6 or abs(axis[-1] - 1.0) > 1e-6):
                raise PuppetError("setting %s: its key positions must run from 0 to 1" % self.name)

    def defaults(self):
        return tuple(self.default)

    def cell(self, value):
        """Where a value lies among the keys, per axis (axis_cell)."""
        return [axis_cell(self.axes[axis], self.lo[axis], self.hi[axis], float(value[axis])) for axis in range(2)]


def axis_cell(keys, lo, hi, value):
    """Where a value lies among one axis's keys, as Inox2D works it out: (first key, second key, the value's place
    in the range, the two keys' places), the place kept between the two keys. On a key: that key and the next
    (the last pair at the end); between keys: the keys either side."""
    v = glam_clamp(value, lo, hi)
    span = hi - lo
    n = (v - lo) / span if span != 0 else float("nan")
    last = len(keys) - 1
    if last == 0:
        i0 = i1 = 0
    else:
        if math.isnan(n):
            n = keys[0]
        exact = [k for k, key in enumerate(keys) if key == n]
        if exact:
            i0, i1 = (last - 1, last) if exact[0] >= last else (exact[0], exact[0] + 1)
        else:
            above = next((k for k, key in enumerate(keys) if key > n), len(keys))
            i0, i1 = max(above - 1, 0), min(above, last)
            if i0 == i1:
                i0, i1 = (last - 1, last) if i1 == last else (i0, i0 + 1)
    beg, end = keys[i0], keys[i1]
    n = glam_clamp(n, beg, end) if not math.isnan(n) else beg
    return i0, i1, n, beg, end


def interpolate(t, beg, end, a, b, nearest):
    """Inox2D's rule between two keys: linear, or the nearer key (the first when halfway)."""
    if nearest:
        return b if (end - t) < (t - beg) else a
    if end == beg:
        return a
    return (t - beg) * (b - a) / (end - beg) + a


class Binding:
    """A setting's hold on one node: a value (or, for a deform, an offset per point) at every key, a grid of
    x keys by y keys."""

    def __init__(self, raw, param, node):
        self.param = param
        self.node = node
        self.kind = raw["param_name"]
        self.nearest = raw["interpolate_mode"] == "Nearest"
        values = raw["values"]
        if not values or any(not isinstance(row, list) or len(row) != len(values[0]) for row in values):
            raise Unreadable("its values are not a grid")
        if self.kind == "deform":
            rows = [[np.asarray(cell, float).reshape(-1, 2) for cell in row] for row in values]
            count = len(node.verts) if node.verts is not None else 0
            grid = np.zeros((len(rows), len(rows[0]) if rows else 0, count, 2))
            for x, row in enumerate(rows):
                for y, cell in enumerate(row):
                    n = min(len(cell), count)      # Inox2D pairs offsets with points as far as both go
                    grid[x, y, :n] = cell[:n]
            self.values = grid
        else:
            self.values = np.asarray([[float(v) for v in row] for row in values], float)
        nx, ny = len(param.axes[0]), len(param.axes[1])
        if self.values.shape[:2] != (nx, ny):
            raise PuppetError("setting %s has a binding without a value for each of its keys" % param.name)

    def at(self, value):
        """The binding's value (or offsets) at the setting's value."""
        (x0, x1, tx, bx, ex), (y0, y1, ty, by, ey) = self.param.cell(value)
        v = self.values

        def along_x(row):
            return interpolate(tx, bx, ex, v[x0, row], v[x1, row], self.nearest)
        return interpolate(ty, by, ey, along_x(y0), along_x(y1), self.nearest)


class Node:
    def __init__(self, raw, parent, index):
        self.raw = raw
        self.index = index                 # in the tree's order (parents before children, depth first)
        self.uuid = raw["uuid"]
        self.name = raw.get("name", "")
        self.type = raw.get("type", "Node")
        self.parent = parent
        self.children = []
        transform = raw.get("transform") or {}
        self.trans = np.array((list(transform.get("trans", [0.0, 0.0, 0.0])) + [0.0, 0.0, 0.0])[:3], float)
        self.rot = np.array((list(transform.get("rot", [0.0, 0.0, 0.0])) + [0.0, 0.0, 0.0])[:3], float)
        self.scale = np.array((list(transform.get("scale", [1.0, 1.0])) + [1.0, 1.0])[:2], float)
        self.zsort = float(raw.get("zsort", 0.0))
        self.lock = bool(raw.get("lockToRoot", False))
        self.bindings = []
        self.verts = self.uvs = self.indices = None
        if self.type == "Part":
            mesh = raw.get("mesh") or {}
            self.verts = np.asarray(mesh.get("verts", []), float).reshape(-1, 2)
            self.uvs = np.asarray(mesh.get("uvs", []), float).reshape(-1, 2)
            self.indices = [int(i) for i in mesh.get("indices", [])]
            textures = raw.get("textures") or []
            if not textures:
                raise PuppetError("part %s has no picture" % self.name)
            self.texture = int(textures[0])
            if len(self.uvs) != len(self.verts):
                raise PuppetError("part %s has %d points but %d texture positions"
                                  % (self.name, len(self.verts), len(self.uvs)))
            if any(i >= len(self.verts) or i < 0 for i in self.indices):
                raise PuppetError("part %s has a triangle with a point it does not have" % self.name)
        if self.drawable:
            self.opacity = float(raw.get("opacity", 1.0))
            blend = raw.get("blend_mode", "Normal")
            self.blend = blend if blend in BLENDS else "Normal"     # Inox2D draws an unknown mode as normal
            self.tint = [float(v) for v in (raw.get("tint") or [1.0, 1.0, 1.0])][:3]
            self.screen = [float(v) for v in (raw.get("screenTint") or [0.0, 0.0, 0.0])][:3]
            self.threshold = float(raw.get("mask_threshold", 0.5))
            self.masks = [(int(m["source"]), m.get("mode", "Mask")) for m in (raw.get("masks") or [])]
            for _, mode in self.masks:
                if mode not in ("Mask", "DodgeMask"):
                    raise PuppetError("part %s is masked in an unknown way (%s)" % (self.name, mode))

    @property
    def drawable(self):
        return self.type in ("Part", "Composite")

    def ancestors(self):
        out, node = [], self.parent
        while node is not None:
            out.append(node)
            node = node.parent
        return out[::-1]


def translate(t):
    m = np.eye(4)
    m[:3, 3] = t
    return m


def rotation(r):
    cx, sx, cy, sy, cz, sz = math.cos(r[0]), math.sin(r[0]), math.cos(r[1]), math.sin(r[1]), math.cos(r[2]), math.sin(r[2])
    rx = np.array([[1, 0, 0, 0], [0, cx, -sx, 0], [0, sx, cx, 0], [0, 0, 0, 1]], float)
    ry = np.array([[cy, 0, sy, 0], [0, 1, 0, 0], [-sy, 0, cy, 0], [0, 0, 0, 1]], float)
    rz = np.array([[cz, -sz, 0, 0], [sz, cz, 0, 0], [0, 0, 1, 0], [0, 0, 0, 1]], float)
    return rx @ ry @ rz


def apply(matrix, points):
    """A 4x4 transform applied to 2D points (z = 0)."""
    return points @ matrix[:2, :2].T + matrix[:2, 3]


class Frame:
    """The puppet worked out at some settings: every node's place, order and opacity, every part's points."""

    def __init__(self, puppet, values):
        self.puppet = puppet
        n = len(puppet.nodes)
        trans = [node.trans.copy() for node in puppet.nodes]
        rot = [node.rot.copy() for node in puppet.nodes]
        scale = [node.scale.copy() for node in puppet.nodes]
        zsort = [node.zsort for node in puppet.nodes]
        opacity = [node.opacity if node.drawable else 1.0 for node in puppet.nodes]
        deform = {node.index: np.zeros_like(node.verts) for node in puppet.parts}
        for param in puppet.params:
            value = values.get(param.name, param.defaults())
            if not isinstance(value, (list, tuple)):
                value = (value, param.default[1])
            for b in param.bindings:
                i = b.node.index
                v = b.at(value)
                if b.kind == "deform":
                    if i in deform:
                        deform[i] = deform[i] + v
                elif b.kind == "opacity":
                    opacity[i] *= float(v)
                elif b.kind == "zSort":
                    zsort[i] += float(v)
                else:
                    part, axis = b.kind[10], "xyz".index(b.kind[-1])
                    if part == "t":
                        trans[i][axis] += float(v)
                    elif part == "r":
                        rot[i][axis] += float(v)
                    else:
                        scale[i][axis] *= float(v)
        self.own = trans                                 # each node's own translation (for local physics)
        self.matrices = [None] * n
        self.zsort = [0.0] * n
        for node in puppet.nodes:
            own = translate(trans[node.index]) @ rotation(rot[node.index]) @ np.diag([*scale[node.index], 1.0, 1.0])
            if node.parent is None:
                self.matrices[node.index], self.zsort[node.index] = own, zsort[node.index]
            else:
                base = puppet.nodes[0] if node.lock else node.parent
                self.matrices[node.index] = self.matrices[base.index] @ own
                self.zsort[node.index] = zsort[node.index] + self.zsort[base.index]
        self.opacity = opacity
        self.deform = deform

    def points(self, part):
        """A part's points on the canvas."""
        return apply(self.matrices[part.index], part.verts + self.deform[part.index])

    def order(self):
        """The drawing order: [(node, [its parts, for a composite])], back to front."""
        p = self.puppet
        roots = sorted(p.roots, key=lambda node: -self.zsort[node.index])
        return [(node, sorted(p.composite_parts.get(node.index, []), key=lambda c: -self.zsort[c.index]))
                for node in roots]


class Puppet:
    """An Inochi2D puppet, read as Standard's renderer reads it. Raises PuppetError when Standard cannot play it."""

    def __init__(self, data):
        payload, self.texture_data = read_file(data)
        self.name = (payload.get("meta") or {}).get("name") or "character"
        if not isinstance(payload.get("physics"), dict) or not isinstance(payload.get("nodes"), dict):
            raise PuppetError("the puppet has no physics settings or no nodes, which Standard's renderer needs")
        self.physics_world = payload["physics"]
        self.nodes = []
        self.by_uuid = {}
        self._build(payload["nodes"], None)
        kinds = sorted({n.type for n in self.nodes if n.type not in SUPPORTED})
        if kinds:
            raise PuppetError("this puppet uses features the renderer does not support yet: %s" % ", ".join(kinds))
        self.params = [Param(raw) for raw in payload.get("param") or []]
        self.param_by_uuid = {p.uuid: p for p in self.params}
        self.param_by_name = {p.name: p for p in self.params}
        self.left_out = []                    # what Standard leaves out of this puppet, in words
        for raw, param in zip(payload.get("param") or [], self.params):
            param.bindings = []
            for b in raw.get("bindings") or []:
                node = self.by_uuid.get(b.get("node"))
                kind, mode = b.get("param_name"), b.get("interpolate_mode")
                if node is None:
                    continue
                if kind not in KINDS or mode not in MODES:
                    self.left_out.append("%s moves %s by a %s %s binding, which Standard leaves out"
                                         % (param.name, node.name, mode, kind))
                    continue
                if kind == "deform" and node.type != "Part":
                    continue                   # Inox2D deforms only parts' meshes
                if kind == "opacity" and not node.drawable:
                    continue
                try:
                    param.bindings.append(Binding(b, param, node))
                except Unreadable as why:
                    self.left_out.append("%s moves %s by a binding Standard cannot read (%s)" % (param.name, node.name, why))
        self.parts = [n for n in self.nodes if n.type == "Part"]
        if not self.parts:
            raise PuppetError("the puppet has no parts to draw")
        self.composite_parts = {}
        for node in self.nodes:
            if node.type == "Composite":
                kids = [c for c in node.children if c.drawable]
                if any(c.type == "Composite" for c in kids):
                    raise PuppetError("composite %s holds another composite, which Standard's renderer cannot draw"
                                      % node.name)
                self.composite_parts[node.index] = kids
        self.roots = [n for n in self.nodes[1:] if n.drawable and not (n.parent and n.parent.type == "Composite")]
        for node in self.nodes:
            if not node.drawable:
                continue
            for source, _ in node.masks:
                s = self.by_uuid.get(source)
                if s is None or not s.drawable:
                    raise PuppetError("%s is masked by something that is not a part" % node.name)
                if s.type == "Composite":
                    raise PuppetError("%s is masked by a composite, which Standard's renderer cannot draw" % node.name)
            if node.masks and node.parent is not None and node.parent.type == "Composite":
                self.left_out.append("%s is masked, but it is inside a composite, where Standard draws no masks"
                                     % node.name)
        self.pendulums = []
        driven = set()
        for node in self.nodes:
            if node.type != "SimplePhysics":
                continue
            raw = node.raw
            param = self.param_by_uuid.get(raw.get("param"))
            if param is None:
                raise PuppetError("physics %s drives a setting the puppet does not have" % node.name)
            if param.uuid in driven:
                raise PuppetError("two physics nodes drive setting %s, which Standard's renderer cannot run" % param.name)
            driven.add(param.uuid)
            if raw.get("model_type") not in MODELS or raw.get("map_mode") not in MAPS:
                raise PuppetError("physics %s: unknown model %r or mapping %r"
                                  % (node.name, raw.get("model_type"), raw.get("map_mode")))
            self.pendulums.append((node, param))

    def _build(self, raw, parent):
        node = Node(raw, parent, len(self.nodes))
        if node.uuid in self.by_uuid:
            raise PuppetError("two nodes share the number %s" % node.uuid)
        self.nodes.append(node)
        self.by_uuid[node.uuid] = node
        for child in raw.get("children") or []:
            node.children.append(self._build(child, node))
        return node

    def defaults(self):
        return {p.name: p.defaults() for p in self.params}

    def frame(self, values=None):
        return Frame(self, values or {})

    def texture(self, number):
        """A texture as straight (not premultiplied) RGBA uint8."""
        if not 0 <= number < len(self.texture_data):
            raise PuppetError("a part uses a picture the puppet does not have")
        _, raw = self.texture_data[number]
        with Image.open(io.BytesIO(raw)) as im:
            return np.asarray(im.convert("RGBA"))

    def random_settings(self, count, seed):
        rng = np.random.default_rng(seed)
        out = [self.defaults()]
        for _ in range(count - 1):
            out.append({p.name: (float(rng.uniform(p.lo[0], p.hi[0])),
                                 float(rng.uniform(p.lo[1], p.hi[1])) if p.vec2 else p.default[1])
                        for p in self.params})
        return out
