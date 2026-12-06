#include "lite/puppet.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <new>

#include "lite/json.hpp"

namespace lite {

float clamp_setting(float value, float lo, float hi) {
    // fmax and fmin pass over a value that is not a number, as Standard's maths library (glam) does when it
    // clamps a setting: such a value counts as the minimum.
    return std::fmin(std::fmax(value, lo), hi);
}

Cell axis_cell(const std::vector<float>& keys, float min, float max, float value) {
    Cell c;
    float v = clamp_setting(value, min, max);
    float span = max - min;
    float n = span != 0.0f ? (v - min) / span : NAN;
    int last = static_cast<int>(keys.size()) - 1;
    if (last > 0) {
        if (std::isnan(n)) n = keys[0];
        // As Inox2D's binary search: on a key, that key and the next (the last pair at the end); between keys,
        // the keys either side.
        int k = static_cast<int>(std::lower_bound(keys.begin(), keys.end(), n) - keys.begin());
        if (k <= last && keys[k] == n) {
            c.i0 = k >= last ? last - 1 : k;
        } else {
            c.i0 = std::clamp(k - 1, 0, last - 1);
        }
        c.i1 = c.i0 + 1;
    }
    c.beg = keys[c.i0];
    c.end = keys[c.i1];
    c.t = std::isnan(n) ? c.beg : clamp_setting(n, c.beg, c.end);
    return c;
}

namespace {

// One axis's keys and weights: the nearer key (the first when halfway), or the two either side.
int axis_weights(const Cell& c, bool nearest, int (&key)[2], float (&weight)[2]) {
    if (nearest) {
        key[0] = (c.end - c.t) < (c.t - c.beg) ? c.i1 : c.i0;
        weight[0] = 1.0f;
        return 1;
    }
    if (c.end == c.beg) {
        key[0] = c.i0;
        weight[0] = 1.0f;
        return 1;
    }
    float f = (c.t - c.beg) / (c.end - c.beg);
    key[0] = c.i0, weight[0] = 1.0f - f;
    key[1] = c.i1, weight[1] = f;
    return 2;
}

}  // namespace

Weights weights(const Param& param, Vec2 value, bool nearest) {
    Cell cx = axis_cell(param.keys, param.min, param.max, value.x);
    Cell cy = param.two_axes ? axis_cell(param.y.keys, param.y.min, param.y.max, value.y) : Cell{};
    int ny = param.two_axes ? static_cast<int>(param.y.keys.size()) : 1;
    int kx[2], ky[2];
    float wx[2], wy[2];
    int nx_used = axis_weights(cx, nearest, kx, wx), ny_used = axis_weights(cy, nearest, ky, wy);
    Weights w;
    for (int a = 0; a < nx_used; ++a)
        for (int b = 0; b < ny_used; ++b) {
            w.key[w.count] = kx[a] * ny + ky[b];
            w.weight[w.count++] = wx[a] * wy[b];
        }
    return w;
}

float bound(const Param& param, std::span<const float> values, Vec2 value, bool nearest) {
    Weights w = weights(param, value, nearest);
    float out = 0.0f;
    for (int k = 0; k < w.count; ++k) out += w.weight[k] * values[w.key[k]];
    return out;
}

bool Masks::any_mask() const {
    return std::any_of(by.begin(), by.end(), [](const MaskSource& m) { return !m.dodge; });
}

void Puppet::Aligned::operator()(uint8_t* p) const { ::operator delete[](p, std::align_val_t(16)); }

int Puppet::param_index(std::string_view param_name) const {
    for (size_t i = 0; i < params.size(); ++i)
        if (params[i].name == param_name) return static_cast<int>(i);
    return -1;
}

Values Puppet::defaults() const {
    Values out;
    out.reserve(params.size());
    for (const auto& p : params) out.push_back(p.defaults());
    return out;
}

namespace {

uint32_t le32(const uint8_t* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | (static_cast<uint32_t>(p[3]) << 24); }

// Reads the index, checking every number and every array it points to; the first problem is kept.
class Reader {
public:
    Reader(const uint8_t* block, size_t size) : block_(block), size_(size) {}

    std::string error;

    bool fail(std::string what) {
        if (error.empty()) error = std::move(what);
        return false;
    }

    bool number(const json::Value& v, float& out, const std::string& what) {
        if (!v.is_number() || !std::isfinite(v.number())) return fail(what + " is not a number");
        out = static_cast<float>(v.number());
        return std::isfinite(out) || fail(what + " is out of range");
    }

    bool whole(const json::Value& v, int64_t lo, int64_t hi, int64_t& out, const std::string& what) {
        double d = v.number(NAN);
        if (!v.is_number() || d != std::floor(d) || d < static_cast<double>(lo) || d > static_cast<double>(hi))
            return fail(what + " is not a whole number in range");
        out = static_cast<int64_t>(d);
        return true;
    }

    bool index(const json::Value& v, size_t count, int& out, const std::string& what) {
        int64_t n;
        if (!whole(v, 0, static_cast<int64_t>(count) - 1, n, what)) return false;
        out = static_cast<int>(n);
        return true;
    }

    bool floats(const json::Value& v, size_t count, float* out, const std::string& what) {
        if (!v.is_array() || v.size() != count) return fail(what + " must be " + std::to_string(count) + " numbers");
        for (size_t i = 0; i < count; ++i)
            if (!number(v[i], out[i], what)) return false;
        return true;
    }

    bool float_list(const json::Value& v, std::vector<float>& out, const std::string& what) {
        if (!v.is_array() || v.size() == 0) return fail(what + " must be a list of numbers");
        out.resize(v.size());
        return floats(v, v.size(), out.data(), what);
    }

    // A pointer to count items of T at offset `at` of the data block, aligned to `align`.
    template <class T>
    bool array(const json::Value& at, uint64_t count, size_t align, const T*& out, const std::string& what) {
        int64_t offset;
        if (!whole(at, 0, static_cast<int64_t>(size_), offset, what + "'s place")) return false;
        if (offset % static_cast<int64_t>(align) != 0) return fail(what + " is not aligned");
        if (count > size_ / sizeof(T) || static_cast<uint64_t>(offset) + count * sizeof(T) > size_)
            return fail(what + " runs past the end of the file");
        out = reinterpret_cast<const T*>(block_ + offset);
        return true;
    }

private:
    const uint8_t* block_;
    size_t size_;
};

size_t key_count(const Param& p) { return p.keys.size() * (p.two_axes ? p.y.keys.size() : 1); }

bool read_keys(Reader& r, const json::Value& v, std::vector<float>& keys, const std::string& what) {
    if (!r.float_list(v, keys, what + " keys")) return false;
    if (keys.size() > Limits::max_keys) return r.fail(what + " has too many keys");
    for (size_t i = 0; i < keys.size(); ++i) {
        if (keys[i] < -1e-6f || keys[i] > 1.0f + 1e-6f) return r.fail(what + ": a key lies outside its range");
        if (i > 0 && keys[i] <= keys[i - 1]) return r.fail(what + ": its keys must increase");
    }
    return true;
}

bool read_param(Reader& r, const json::Value& v, Param& p, const std::string& what) {
    if (!v["name"].is_string() || v["name"].string().empty()) return r.fail(what + " has no name");
    p.name = v["name"].string();
    if (!r.number(v["min"], p.min, what + " min") || !r.number(v["max"], p.max, what + " max") ||
        !r.number(v["default"], p.def, what + " default") || !read_keys(r, v["keys"], p.keys, what))
        return false;
    if (const json::Value* y = v.find("y")) {
        p.two_axes = true;
        if (!r.number((*y)["min"], p.y.min, what + " y min") || !r.number((*y)["max"], p.y.max, what + " y max") ||
            !r.number((*y)["default"], p.y.def, what + " y default") || !read_keys(r, (*y)["keys"], p.y.keys, what + " y"))
            return false;
    }
    if (key_count(p) > Limits::max_keys) return r.fail(what + " has too many keys");
    return true;
}

// A value per key of the setting a binding names (x keys by y keys), and whether it goes to the nearest key.
bool read_bound(Reader& r, const json::Value& v, const std::vector<Param>& params, int& param,
                std::vector<float>& values, bool& nearest, const std::string& what) {
    if (!r.index(v["param"], params.size(), param, what + "'s setting") || !r.float_list(v["values"], values, what + "'s values"))
        return false;
    if (values.size() != key_count(params[param])) return r.fail(what + " needs one value per key of its setting");
    nearest = v["nearest"].boolean(false);
    return true;
}

bool read_node(Reader& r, const json::Value& v, int own, const std::vector<Param>& params, Node& n) {
    std::string what = "node " + std::to_string(own);
    n.name = v["name"].string();
    int64_t parent;
    if (!r.whole(v["parent"], own == 0 ? -1 : 0, own - 1, parent, what + "'s parent")) return false;
    if (own > 0 && parent < 0) return r.fail(what + " has no parent");
    n.parent = static_cast<int>(parent);
    float t[3], rot[3], s[2];
    if (!r.floats(v["trans"], 3, t, what + " translation") || !r.floats(v["rot"], 3, rot, what + " rotation") ||
        !r.floats(v["scale"], 2, s, what + " scale"))
        return false;
    n.trans = {t[0], t[1], t[2]};
    n.rot = {rot[0], rot[1], rot[2]};
    n.scale = {s[0], s[1]};
    if (v.find("z") && !r.number(v["z"], n.z, what + "'s place in the drawing order")) return false;
    n.lock = v["lock"].boolean(false);
    if (const json::Value* moves = v.find("moves")) {
        if (!moves->is_array()) return r.fail(what + "'s moves must be a list");
        static const char* kinds[] = {"tx", "ty", "rx", "ry", "rz", "sx", "sy", "z"};
        for (const auto& m : moves->items()) {
            Move move;
            const std::string& kind = m["kind"].string();
            auto found = std::find_if(std::begin(kinds), std::end(kinds), [&](const char* k) { return kind == k; });
            if (found == std::end(kinds)) return r.fail(what + " has a move of an unknown kind");
            move.kind = static_cast<MoveKind>(found - std::begin(kinds));
            if (!read_bound(r, m, params, move.param, move.values, move.nearest, what + "'s move")) return false;
            n.moves.push_back(std::move(move));
        }
    }
    return true;
}

bool read_texture(Reader& r, const json::Value& v, int number, Texture& t) {
    std::string what = "picture " + std::to_string(number);
    int64_t w, h;
    if (!r.whole(v["width"], 1, Limits::max_texture_side, w, what + "'s width") ||
        !r.whole(v["height"], 1, Limits::max_texture_side, h, what + "'s height"))
        return false;
    t.width = static_cast<int>(w);
    t.height = static_cast<int>(h);
    uint64_t texels = static_cast<uint64_t>(w) * static_cast<uint64_t>(h);
    const std::string& encoding = v["encoding"].string();
    if (encoding == "p8") {
        t.encoding = Encoding::P8;
        int64_t colours;
        if (!r.whole(v["colours"], 1, 256, colours, what + "'s palette size")) return false;
        t.colours = static_cast<int>(colours);
        if (!r.array(v["at"], texels, 1, t.texels, what) ||
            !r.array(v["palette"], static_cast<uint64_t>(colours) * 4, 4, t.palette, what + "'s palette"))
            return false;
        for (uint64_t i = 0; i < texels; ++i)
            if (t.texels[i] >= colours) return r.fail(what + " uses a colour its palette does not have");
    } else if (encoding == "rgb565a8") {
        t.encoding = Encoding::RGB565A8;
        const uint16_t* colour;
        if (!r.array(v["at"], texels, 2, colour, what) || !r.array(v["alpha"], texels, 1, t.alpha, what + "'s opacity"))
            return false;
        t.texels = reinterpret_cast<const uint8_t*>(colour);
    } else if (encoding == "rgba8") {
        t.encoding = Encoding::RGBA8;
        if (!r.array(v["at"], texels * 4, 4, t.texels, what)) return false;
    } else {
        return r.fail(what + " is stored in an unknown way");
    }
    return true;
}

bool read_look(Reader& r, const json::Value& v, const Puppet& p, Look& look, const std::string& what) {
    if (!r.number(v["opacity"], look.opacity, what + "'s opacity")) return false;
    if (const json::Value* fades = v.find("fades")) {
        for (const auto& f : fades->items()) {
            Fade fade;
            if (!read_bound(r, f, p.params, fade.param, fade.values, fade.nearest, what + "'s fade")) return false;
            look.fades.push_back(std::move(fade));
        }
    }
    if (const json::Value* blend = v.find("blend")) {
        static const char* names[] = {"normal", "multiply", "color_dodge", "linear_dodge", "screen", "clip_to_lower",
                                      "slice_from_lower"};
        const std::string& name = blend->string();
        auto found = std::find_if(std::begin(names), std::end(names), [&](const char* n) { return name == n; });
        if (found == std::end(names)) return r.fail(what + " is blended in an unknown way");
        look.blend = static_cast<Blend>(found - std::begin(names));
    }
    float c[3];
    if (v.find("tint")) {
        if (!r.floats(v["tint"], 3, c, what + "'s tint")) return false;
        look.tint = {c[0], c[1], c[2]};
    }
    if (v.find("screen")) {
        if (!r.floats(v["screen"], 3, c, what + "'s screen tint")) return false;
        look.screen = {c[0], c[1], c[2]};
    }
    if (const json::Value* masks = v.find("masks")) {
        if (!r.number((*masks)["threshold"], look.masks.threshold, what + "'s mask threshold")) return false;
        for (const auto& m : (*masks)["by"].items()) {
            MaskSource source;
            if (!r.index(m["part"], p.parts.size(), source.part, what + "'s mask")) return false;
            source.dodge = m["dodge"].boolean(false);
            look.masks.by.push_back(source);
        }
    }
    return true;
}

bool read_part(Reader& r, const json::Value& v, int number, Puppet& p, Part& part) {
    std::string what = "part " + std::to_string(number);
    part.name = v["name"].string();
    int64_t points, triangles;
    if (!r.index(v["node"], p.nodes.size(), part.node, what + "'s node") ||
        !r.index(v["texture"], p.textures.size(), part.texture, what + "'s picture") ||
        !r.whole(v["points"], 0, 65536, points, what + "'s point count") ||
        !r.whole(v["triangles"], 0, 1 << 22, triangles, what + "'s triangle count"))
        return false;
    part.points = static_cast<uint32_t>(points);
    part.triangles = static_cast<uint32_t>(triangles);
    if (!r.array(v["at"], part.points * 2ull, 4, part.xy, what + "'s points") ||
        !r.array(v["uvs"], part.points * 2ull, 4, part.uv, what + "'s texture positions") ||
        !r.array(v["indices"], part.triangles * 3ull, 2, part.indices, what + "'s triangles"))
        return false;
    for (uint64_t i = 0; i < part.triangles * 3ull; ++i)
        if (part.indices[i] >= part.points) return r.fail(what + " has a triangle with a point it does not have");
    for (uint64_t i = 0; i < part.points * 2ull; ++i)
        if (!std::isfinite(part.xy[i]) || !std::isfinite(part.uv[i])) return r.fail(what + " has a point that is not a number");
    if (const json::Value* deforms = v.find("deforms")) {
        for (const auto& d : deforms->items()) {
            Deform deform;
            if (!r.index(d["param"], p.params.size(), deform.param, what + "'s movement setting") ||
                !r.number(d["scale"], deform.scale, what + "'s movement scale"))
                return false;
            const json::Value& keys = d["keys"];
            if (!keys.is_array() || keys.size() != key_count(p.params[deform.param]))
                return r.fail(what + ": a movement needs one entry per key of its setting");
            for (const auto& key : keys.items()) {
                if (key.is_number() && key.number() == -1) {
                    deform.keys.push_back(nullptr);
                    continue;
                }
                const int16_t* offsets;
                if (!r.array(key, part.points * 2ull, 2, offsets, what + "'s movement")) return false;
                deform.keys.push_back(offsets);
            }
            deform.nearest = d["nearest"].boolean(false);
            part.deforms.push_back(std::move(deform));
        }
    }
    return read_look(r, v, p, part.look, what);
}

bool read_pendulum(Reader& r, const json::Value& v, int number, const Puppet& p, Pendulum& pd) {
    std::string what = "pendulum " + std::to_string(number);
    if (!r.index(v["node"], p.nodes.size(), pd.node, what + "'s node") ||
        !r.index(v["param"], p.params.size(), pd.param, what + "'s setting"))
        return false;
    const std::string& model = v["model"].string();
    if (model == "rigid") pd.model = PendulumModel::Rigid;
    else if (model == "spring") pd.model = PendulumModel::Spring;
    else return r.fail(what + " is of an unknown kind");
    const std::string& map = v["map"].string();
    if (map == "angle_length") pd.map = PendulumMap::AngleLength;
    else if (map == "length_angle") pd.map = PendulumMap::LengthAngle;
    else if (map == "xy") pd.map = PendulumMap::XY;
    else if (map == "yx") pd.map = PendulumMap::YX;
    else return r.fail(what + " gives its setting in an unknown way");
    float scale[2];
    if (!r.number(v["gravity"], pd.gravity, what) || !r.number(v["length"], pd.length, what) ||
        !r.number(v["frequency"], pd.frequency, what) || !r.number(v["angle_damping"], pd.angle_damping, what) ||
        !r.number(v["length_damping"], pd.length_damping, what) || !r.floats(v["output_scale"], 2, scale, what))
        return false;
    if (pd.length <= 0) return r.fail(what + " has no length");
    pd.output_scale = {scale[0], scale[1]};
    pd.local_only = v["local_only"].boolean(false);
    return true;
}

}  // namespace

std::unique_ptr<Puppet> Puppet::load(std::span<const uint8_t> file, std::string& error) {
    if (file.size() < 16) return error = "not a Lite puppet: too short", nullptr;
    if (std::memcmp(file.data(), "LPUP", 4) != 0) return error = "not a Lite puppet", nullptr;
    uint32_t version = le32(file.data() + 4), index_bytes = le32(file.data() + 8), data_bytes = le32(file.data() + 12);
    if (version != 2)
        return error = "Lite puppet format " + std::to_string(version) + "; this reads format 2 (make it again "
                       "with Character Studio Lite)", nullptr;
    if (16ull + index_bytes + data_bytes != file.size() || (16 + index_bytes) % 16 != 0)
        return error = "the Lite puppet is damaged: its sizes do not add up", nullptr;
    if (file.size() > Limits::max_bytes) return error = "the Lite puppet is too large", nullptr;

    auto puppet = std::unique_ptr<Puppet>(new Puppet());
    puppet->bytes_.reset(static_cast<uint8_t*>(::operator new[](file.size(), std::align_val_t(16))));
    puppet->size_ = file.size();
    std::memcpy(puppet->bytes_.get(), file.data(), file.size());
    const uint8_t* base = puppet->bytes_.get();

    json::Value index;
    std::string why;
    if (!json::parse(std::string_view(reinterpret_cast<const char*>(base + 16), index_bytes), index, &why))
        return error = "the Lite puppet's index is damaged: " + why, nullptr;
    if (!index.is_object() || index["format"].number() != 2) return error = "the Lite puppet's index is not format 2", nullptr;

    Puppet& p = *puppet;
    Reader r(base + 16 + index_bytes, data_bytes);
    p.name = index["name"].string();
    float bounds[4];
    if (!r.floats(index["bounds"], 4, bounds, "the bounds")) return error = r.error, nullptr;
    p.bounds = {bounds[0], bounds[1], bounds[2], bounds[3]};
    if (const json::Value* face = index.find("face")) {
        float f[4];
        if (!r.floats(*face, 4, f, "the face")) return error = r.error, nullptr;
        if (!(f[2] > f[0] && f[3] > f[1])) return error = "the Lite puppet is damaged: its face has no size", nullptr;
        p.face = std::array<float, 4>{f[0], f[1], f[2], f[3]};
    }
    const json::Value& physics = index["physics"];
    if (!r.number(physics["pixels_per_meter"], p.pixels_per_meter, "pixels per metre") ||
        !r.number(physics["gravity"], p.gravity, "gravity"))
        return error = r.error, nullptr;

    const auto& params = index["params"];
    if (!params.is_array() || params.size() > Limits::max_params) return error = "the settings are missing or too many", nullptr;
    p.params.resize(params.size());
    for (size_t i = 0; i < params.size(); ++i)
        if (!read_param(r, params[i], p.params[i], "setting " + std::to_string(i))) return error = r.error, nullptr;

    const auto& nodes = index["nodes"];
    if (!nodes.is_array() || nodes.size() == 0 || nodes.size() > Limits::max_nodes)
        return error = "the joints are missing or too many", nullptr;
    p.nodes.resize(nodes.size());
    for (size_t i = 0; i < nodes.size(); ++i)
        if (!read_node(r, nodes[i], static_cast<int>(i), p.params, p.nodes[i])) return error = r.error, nullptr;

    const auto& textures = index["textures"];
    if (!textures.is_array() || textures.size() > Limits::max_parts) return error = "the pictures are missing or too many", nullptr;
    p.textures.resize(textures.size());
    for (size_t i = 0; i < textures.size(); ++i)
        if (!read_texture(r, textures[i], static_cast<int>(i), p.textures[i])) return error = r.error, nullptr;

    const auto& parts = index["parts"];
    if (!parts.is_array() || parts.size() == 0 || parts.size() > Limits::max_parts)
        return error = "the parts are missing or too many", nullptr;
    p.parts.resize(parts.size());
    for (size_t i = 0; i < parts.size(); ++i) {
        if (!read_part(r, parts[i], static_cast<int>(i), p, p.parts[i])) return error = r.error, nullptr;
        p.total_points += p.parts[i].points;
    }
    if (p.total_points > Limits::max_points) return error = "the puppet has too many points", nullptr;

    const auto& composites = index["composites"];
    if (!composites.is_null() && !composites.is_array()) return error = "the composites must be a list", nullptr;
    p.composites.resize(composites.size());
    std::vector<bool> inside(p.parts.size(), false);
    for (size_t i = 0; i < composites.size(); ++i) {
        const json::Value& v = composites[i];
        Composite& c = p.composites[i];
        std::string what = "composite " + std::to_string(i);
        c.name = v["name"].string();
        if (!r.index(v["node"], p.nodes.size(), c.node, what + "'s node") || !read_look(r, v, p, c.look, what))
            return error = r.error, nullptr;
        for (const auto& item : v["parts"].items()) {
            int n;
            if (!r.index(item, p.parts.size(), n, what + "'s parts") || inside[n])
                return error = what + " holds a part that is in another composite", nullptr;
            inside[n] = true;
            c.parts.push_back(n);
        }
    }

    const auto& draw = index["draw"];
    if (!draw.is_array()) return error = "the drawing order is missing", nullptr;
    std::vector<bool> drawn(p.parts.size(), false), drawn_composite(p.composites.size(), false);
    for (const auto& item : draw.items()) {
        DrawItem d;
        if (item.find("composite")) {
            d.composite = true;
            if (!r.index(item["composite"], p.composites.size(), d.index, "the drawing order") || drawn_composite[d.index])
                return error = "the drawing order must name every composite once", nullptr;
            drawn_composite[d.index] = true;
        } else {
            if (!r.index(item["part"], p.parts.size(), d.index, "the drawing order") || drawn[d.index] || inside[d.index])
                return error = "the drawing order must name every part outside a composite once", nullptr;
            drawn[d.index] = true;
        }
        p.draw.push_back(d);
    }
    for (size_t i = 0; i < p.parts.size(); ++i)
        if (!drawn[i] && !inside[i]) return error = "the drawing order must name every part outside a composite once", nullptr;
    for (size_t i = 0; i < p.composites.size(); ++i)
        if (!drawn_composite[i]) return error = "the drawing order must name every composite once", nullptr;

    const auto& pendulums = index["pendulums"];
    if (!pendulums.is_null() && !pendulums.is_array()) return error = "the pendulums must be a list", nullptr;
    p.pendulums.resize(pendulums.size());
    for (size_t i = 0; i < pendulums.size(); ++i)
        if (!read_pendulum(r, pendulums[i], static_cast<int>(i), p, p.pendulums[i])) return error = r.error, nullptr;
    return puppet;
}

Pose::Pose(const Puppet& puppet)
    : puppet_(puppet),
      matrices_(puppet.nodes.size()),
      translations_(puppet.nodes.size()),
      z_(puppet.nodes.size(), 0.0f),
      points_(puppet.total_points),
      first_(puppet.parts.size()),
      opacity_(puppet.parts.size(), 1.0f),
      composite_opacity_(puppet.composites.size(), 1.0f),
      linear_(puppet.params.size()),
      nearest_(puppet.params.size()),
      order_(puppet.draw),
      composite_order_(puppet.composites.size()) {
    uint32_t at = 0;
    for (size_t i = 0; i < puppet.parts.size(); ++i) {
        first_[i] = at;
        at += puppet.parts[i].points;
    }
    for (size_t c = 0; c < puppet.composites.size(); ++c) composite_order_[c] = puppet.composites[c].parts;
}

void Pose::prepare_weights(std::span<const Vec2> values) {
    for (size_t i = 0; i < puppet_.params.size(); ++i) {
        linear_[i] = weights(puppet_.params[i], values[i], false);
        nearest_[i] = weights(puppet_.params[i], values[i], true);
    }
}

float Pose::value_of(int param, std::span<const float> values, bool nearest) const {
    const Weights& w = nearest ? nearest_[param] : linear_[param];
    float out = 0.0f;
    for (int k = 0; k < w.count; ++k) out += w.weight[k] * values[w.key[k]];
    return out;
}

float Pose::look_opacity(const Look& look) const {
    float opacity = look.opacity;
    for (const Fade& f : look.fades) opacity *= value_of(f.param, f.values, f.nearest);
    return opacity;
}

void Pose::update_nodes(std::span<const Vec2> values) {
    prepare_weights(values);
    for (size_t i = 0; i < puppet_.nodes.size(); ++i) {
        const Node& n = puppet_.nodes[i];
        Vec3 t = n.trans, r = n.rot;
        Vec2 s = n.scale;
        float z = n.z;
        for (const Move& m : n.moves) {
            float v = value_of(m.param, m.values, m.nearest);
            switch (m.kind) {
                case MoveKind::TX: t.x += v; break;
                case MoveKind::TY: t.y += v; break;
                case MoveKind::RX: r.x += v; break;
                case MoveKind::RY: r.y += v; break;
                case MoveKind::RZ: r.z += v; break;
                case MoveKind::SX: s.x *= v; break;
                case MoveKind::SY: s.y *= v; break;
                case MoveKind::Z: z += v; break;
            }
        }
        translations_[i] = t;
        Mat4 own = Mat4::translate(t) * Mat4::rotate_x(r.x) * Mat4::rotate_y(r.y) * Mat4::rotate_z(r.z) * Mat4::scale(s.x, s.y);
        if (n.parent < 0) {
            matrices_[i] = own;
            z_[i] = z;
        } else {
            int base = n.lock ? 0 : n.parent;   // a node locked to the root is placed from the root
            matrices_[i] = matrices_[base] * own;
            z_[i] = z + z_[base];
        }
    }
}

void Pose::update(std::span<const Vec2> values) {
    update_nodes(values);
    for (size_t i = 0; i < puppet_.parts.size(); ++i) {
        const Part& part = puppet_.parts[i];
        Vec2* out = points_.data() + first_[i];
        for (uint32_t k = 0; k < part.points; ++k) out[k] = {part.xy[2 * k], part.xy[2 * k + 1]};
        for (const Deform& d : part.deforms) {
            const Weights& w = d.nearest ? nearest_[d.param] : linear_[d.param];
            for (int j = 0; j < w.count; ++j) {
                const int16_t* key = d.keys[w.key[j]];
                if (!key || w.weight[j] == 0.0f) continue;
                float s = w.weight[j] * d.scale;
                for (uint32_t k = 0; k < part.points; ++k) {
                    out[k].x += s * key[2 * k];
                    out[k].y += s * key[2 * k + 1];
                }
            }
        }
        const Mat4& m = matrices_[part.node];
        for (uint32_t k = 0; k < part.points; ++k) out[k] = m.apply(out[k]);
        opacity_[i] = look_opacity(part.look);
    }
    for (size_t c = 0; c < puppet_.composites.size(); ++c) composite_opacity_[c] = look_opacity(puppet_.composites[c].look);
    // The drawing order, as Inox2D sorts it: further back (larger) first, equals in the tree's order.
    auto node_of = [&](const DrawItem& d) {
        return d.composite ? puppet_.composites[d.index].node : puppet_.parts[d.index].node;
    };
    order_.assign(puppet_.draw.begin(), puppet_.draw.end());
    std::stable_sort(order_.begin(), order_.end(), [&](const DrawItem& a, const DrawItem& b) { return z_[node_of(a)] > z_[node_of(b)]; });
    for (size_t c = 0; c < puppet_.composites.size(); ++c) {
        auto& inside = composite_order_[c];
        inside.assign(puppet_.composites[c].parts.begin(), puppet_.composites[c].parts.end());
        std::stable_sort(inside.begin(), inside.end(), [&](int a, int b) { return z_[puppet_.parts[a].node] > z_[puppet_.parts[b].node]; });
    }
}

}  // namespace lite
