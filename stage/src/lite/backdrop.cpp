#include "lite/backdrop.hpp"

#include <algorithm>
#include <cmath>

namespace lite {

namespace {

float channel(uint32_t pixel, int k) { return static_cast<float>((pixel >> (8 * k)) & 255u); }

// One axis of the image crate's triangle-filter resize (what Standard's stage makes smaller pictures with): each
// new pixel a weighted mean of the old ones under a triangle as wide as the step between new pixels.
struct Taps {
    int first = 0;
    std::vector<float> weights;
};

std::vector<Taps> triangle_taps(int from, int to) {
    std::vector<Taps> out(static_cast<size_t>(to));
    const float ratio = static_cast<float>(from) / static_cast<float>(to);
    const float scale = std::max(ratio, 1.0f), support = scale;
    for (int i = 0; i < to; ++i) {
        const float centre = (static_cast<float>(i) + 0.5f) * ratio;
        const int left = std::clamp(static_cast<int>(std::floor(centre - support)), 0, from - 1);
        const int right = std::clamp(static_cast<int>(std::ceil(centre + support)), left + 1, from);
        Taps& t = out[static_cast<size_t>(i)];
        t.first = left;
        float sum = 0;
        for (int j = left; j < right; ++j) {
            float w = std::max(0.0f, 1.0f - std::fabs((static_cast<float>(j) + 0.5f - centre) / scale));
            t.weights.push_back(w);
            sum += w;
        }
        if (sum <= 0) {
            t.weights.assign(t.weights.size(), 0.0f);
            t.weights[0] = 1.0f;
            sum = 1.0f;
        }
        for (float& w : t.weights) w /= sum;
    }
    return out;
}

Image resized(const Image& in, int w, int h) {
    // Across, then down, each channel as it is (as the image crate does: no premultiplying).
    std::vector<float> across(static_cast<size_t>(w) * in.height * 4);
    const auto tx = triangle_taps(in.width, w), ty = triangle_taps(in.height, h);
    for (int y = 0; y < in.height; ++y)
        for (int x = 0; x < w; ++x) {
            float sum[4] = {0, 0, 0, 0};
            const Taps& t = tx[static_cast<size_t>(x)];
            for (size_t j = 0; j < t.weights.size(); ++j) {
                uint32_t p = in.pixels[static_cast<size_t>(y) * in.width + t.first + static_cast<int>(j)];
                for (int k = 0; k < 4; ++k) sum[k] += t.weights[j] * channel(p, k);
            }
            for (int k = 0; k < 4; ++k) across[(static_cast<size_t>(y) * w + x) * 4 + k] = sum[k];
        }
    Image out;
    out.width = w;
    out.height = h;
    out.pixels.resize(static_cast<size_t>(w) * h);
    for (int y = 0; y < h; ++y) {
        const Taps& t = ty[static_cast<size_t>(y)];
        for (int x = 0; x < w; ++x) {
            float sum[4] = {0, 0, 0, 0};
            for (size_t j = 0; j < t.weights.size(); ++j)
                for (int k = 0; k < 4; ++k) sum[k] += t.weights[j] * across[((t.first + j) * w + x) * 4 + k];
            uint32_t p = 0;
            for (int k = 0; k < 4; ++k) p |= static_cast<uint32_t>(std::clamp(std::lround(sum[k]), 0L, 255L)) << (8 * k);
            out.pixels[static_cast<size_t>(y) * w + x] = p;
        }
    }
    return out;
}

}  // namespace

bool BackdropSpec::parse(const json::Value& v, std::optional<BackdropSpec>& out, std::string& why) {
    out.reset();
    if (v.is_null()) return true;
    const json::Value* path = v.is_object() ? v.find("path") : nullptr;
    if (!path || !path->is_string() || path->string().empty()) return why = "a background needs a \"path\"", false;
    BackdropSpec spec;
    spec.path = path->string();
    auto number = [&](const char* key, float fallback, double top, const char* top_text, float& into) {
        const json::Value* x = v.find(key);
        if (!x || x->is_null()) {
            into = fallback;
            return true;
        }
        if (!x->is_number() || x->number() < 0.0 || x->number() > top) {
            why = std::string("a background's ") + key + " is a number from 0 to " + top_text;
            return false;
        }
        into = static_cast<float>(x->number());
        return true;
    };
    if (!number("dim", 0.0f, 0.9, "0.9", spec.dim) || !number("parallax", 1.0f, 1.0, "1", spec.parallax)) return false;
    out = std::move(spec);
    return true;
}

std::array<float, 4> cover(int picture_w, int picture_h, int screen_w, int screen_h, float zoom, Vec2 shift) {
    const float ai = static_cast<float>(std::max(picture_w, 1)) / static_cast<float>(std::max(picture_h, 1));
    const float av = static_cast<float>(std::max(screen_w, 1)) / static_cast<float>(std::max(screen_h, 1));
    float w = 1.0f, h = 1.0f;
    if (ai > av)
        w = av / ai;
    else
        h = ai / av;
    w /= std::max(zoom, 1.0f);
    h /= std::max(zoom, 1.0f);
    const float room_x = (1.0f - w) / 2.0f, room_y = (1.0f - h) / 2.0f;
    return {0.5f - w / 2.0f + std::clamp(shift.x, -1.0f, 1.0f) * room_x,
            0.5f - h / 2.0f + std::clamp(shift.y, -1.0f, 1.0f) * room_y, w, h};
}

Image fit_for_screen(Image picture, int screen_w, int screen_h) {
    if (picture.width <= 0 || picture.height <= 0) return picture;
    const float s = std::min(1.0f, std::max(static_cast<float>(std::max(screen_w, 1)) * 1.1f / static_cast<float>(picture.width),
                                            static_cast<float>(std::max(screen_h, 1)) * 1.1f / static_cast<float>(picture.height)));
    if (s >= 0.9f) return picture;
    const int w = std::max(1, static_cast<int>(std::lround(static_cast<float>(picture.width) * s)));
    const int h = std::max(1, static_cast<int>(std::lround(static_cast<float>(picture.height) * s)));
    return resized(picture, w, h);
}

void Backdrop::set(std::optional<BackdropSpec> spec, std::shared_ptr<const Image> picture) {
    if (spec == spec_) return;
    if (spec && spec_ && spec->path == spec_->path && current_) {
        // The same picture, only drawn differently: no need to read it again, nor to fade.
        current_->dim = spec->dim;
        current_->parallax = spec->parallax;
        spec_ = std::move(spec);
        return;
    }
    std::optional<Layer> layer;
    if (spec && picture) layer = Layer{std::move(picture), spec->dim, spec->parallax};
    previous_ = std::move(current_);
    current_ = std::move(layer);
    fade_ = 0.0f;
    spec_ = std::move(spec);
}

void Backdrop::update(float dt, float turn, float nod) {
    if (fade_ < 1.0f) {
        fade_ = std::min(1.0f, fade_ + dt / kFade);
        if (fade_ >= 1.0f) previous_.reset();
    }
    const float k = 1.0f - std::exp(-dt / kFollow);
    const Vec2 want{-std::clamp(turn, -1.0f, 1.0f), std::clamp(nod, -1.0f, 1.0f) * 0.5f};
    offset_.x += (want.x - offset_.x) * k;
    offset_.y += (want.y - offset_.y) * k;
}

void Backdrop::draw(Surface& strip, int y0, int screen_w, int screen_h) const {
    if (previous_) draw_layer(*previous_, current_ ? 1.0f : 1.0f - fade_, strip, y0, screen_w, screen_h);
    if (current_) draw_layer(*current_, previous_ || fade_ < 1.0f ? fade_ : 1.0f, strip, y0, screen_w, screen_h);
}

void Backdrop::draw_layer(const Layer& layer, float alpha, Surface& strip, int y0, int screen_w, int screen_h) const {
    const Image& im = *layer.picture;
    if (alpha <= 0.0f || im.width <= 0 || im.height <= 0 || screen_w <= 0 || screen_h <= 0) return;
    const auto uv = cover(im.width, im.height, screen_w, screen_h, 1.0f + 2.0f * kDrift * layer.parallax, offset_ * layer.parallax);
    const float shade = (1.0f - layer.dim) / 255.0f, keep = 1.0f - alpha;
    const int cols = std::min(strip.width, screen_w);
    // Where each column samples the picture (the same on every row): two texels and the share of the second.
    std::vector<int> left(static_cast<size_t>(cols)), right(static_cast<size_t>(cols));
    std::vector<float> share(static_cast<size_t>(cols));
    for (int x = 0; x < cols; ++x) {
        const float tx = (uv[0] + (static_cast<float>(x) + 0.5f) / static_cast<float>(screen_w) * uv[2]) * static_cast<float>(im.width) - 0.5f;
        const float fl = std::floor(tx);
        left[static_cast<size_t>(x)] = std::clamp(static_cast<int>(fl), 0, im.width - 1);
        right[static_cast<size_t>(x)] = std::clamp(static_cast<int>(fl) + 1, 0, im.width - 1);
        share[static_cast<size_t>(x)] = tx - fl;
    }
    for (int row = 0; row < strip.height && y0 + row < screen_h; ++row) {
        const float ty = (uv[1] + (static_cast<float>(y0 + row) + 0.5f) / static_cast<float>(screen_h) * uv[3]) * static_cast<float>(im.height) - 0.5f;
        const float fl = std::floor(ty), fy = ty - fl;
        const uint32_t* top = im.pixels.data() + static_cast<size_t>(std::clamp(static_cast<int>(fl), 0, im.height - 1)) * im.width;
        const uint32_t* bottom = im.pixels.data() + static_cast<size_t>(std::clamp(static_cast<int>(fl) + 1, 0, im.height - 1)) * im.width;
        uint32_t* out = strip.pixels + static_cast<size_t>(row) * strip.stride;
        for (int x = 0; x < cols; ++x) {
            const size_t c = static_cast<size_t>(x);
            const float fx = share[c];
            const uint32_t p00 = top[left[c]], p10 = top[right[c]], p01 = bottom[left[c]], p11 = bottom[right[c]];
            uint32_t was = out[x], now = 0;
            for (int k = 0; k < 3; ++k) {
                const float a = channel(p00, k) + (channel(p10, k) - channel(p00, k)) * fx;
                const float b = channel(p01, k) + (channel(p11, k) - channel(p01, k)) * fx;
                const float colour = (a + (b - a) * fy) * shade;   // 0..1: the picture's colour, darkened
                const float blended = colour * alpha + channel(was, k) / 255.0f * keep;
                now |= static_cast<uint32_t>(std::clamp(std::lround(blended * 255.0f), 0L, 255L)) << (8 * k);
            }
            // The picture's own transparency is not used (as on Standard): the fade is its opacity.
            const float a_out = alpha + channel(was, 3) / 255.0f * keep;
            now |= static_cast<uint32_t>(std::clamp(std::lround(a_out * 255.0f), 0L, 255L)) << 24;
            out[x] = now;
        }
    }
}

}  // namespace lite
