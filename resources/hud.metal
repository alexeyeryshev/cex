// Draws the HUD. `src/hud/sketch.hpp` makes the shapes, and the app compiles this file on first use.
// Lengths are points. Colors are linear light, multiplied by their alpha.
#include <metal_stdlib>
using namespace metal;

enum class Kind : uint { pill, glow, gradient, glass, curve, rim, edge, island, buttons, text, word, plate };
enum class Rim : uint { sanguine, garnet, flare, pearl, split, prism, grail };

struct Shape {
    float4 rect, clip, fill, line, a, b;
    Kind   kind;
    float  alpha;
    Rim    rim;
    int    label;
};
struct Frame {
    float2 size;
    float  scale;  // Pixels for each point.
};
struct Corner {
    float4 at [[position]];
    uint   index [[flat]];
};

vertex Corner shape_corner(uint corner [[vertex_id]], uint index [[instance_id]], device const Shape * shapes [[buffer(0)]], constant Frame & frame [[buffer(1)]]) {
    device const Shape & s = shapes[index];
    float2 from = s.rect.xy, to = s.rect.xy + s.rect.zw, margin = 1.5;
    if (s.kind == Kind::pill && s.a.y > 0) margin = 2.4 * s.a.y + abs(s.a.z) + 2;  // The shadow.
    if (s.kind == Kind::word) margin = float2(12, 6);                               // The lens moves the letters.
    if (s.kind == Kind::curve) from = min(min(s.rect.xy, s.rect.zw), s.a.xy), to = max(max(s.rect.xy, s.rect.zw), s.a.xy), margin = s.a.z + 1;
    float2 at = mix(from - margin, to + margin, float2(corner & 1, corner >> 1));
    return { float4(at / frame.size * float2(2, -2) + float2(-1, 1), 0, 1), index };
}

// --- Parts of all shapes ------------------------------------------------------------------------------------------

static float  bell(float x) { return exp(-x * x); }
static float3 bell(float3 x) { return exp(-x * x); }
static float  largest(float3 c) { return max(c.r, max(c.g, c.b)); }
static float4 over(float4 top, float4 below) { return top + below * (1 - saturate(top.a)); }
static float  encoded(float c) { return c <= 0.0031308 ? c * 12.92 : 1.055 * pow(c, 1 / 2.4) - 0.055; }  // To sRGB.

// The distance from the edge of a pill, negative inside, and the part of a pixel that is inside.
static float pill_distance(float2 p, float2 extent) {
    float radius = min(extent.x, extent.y);
    return length(max(abs(p) - extent + radius, 0)) - radius;
}
static float covered(float distance, float scale) { return saturate(0.5 - distance * scale); }

// Noise below one step of 8 bits. Without it, a soft light shows bands.
static float  noise(float2 pixel) { return (fract(52.9829189 * fract(dot(pixel, float2(0.06711056, 0.00583715)))) - 0.5) / 255; }
static float4 dithered(float4 c, float2 pixel) {
    float3 slope = clamp(2.27488 * pow(max(c.rgb / max(c.a, 1e-6), 0.0031308), 7.0 / 12), 1 / 12.92, 1.0);
    return float4(max(c.rgb + noise(pixel) * slope * c.a, 0), c.a);
}

// The direction to the nearest edge. It changes smoothly everywhere, so the light has no seams.
static float2 pill_normal(float2 p, float2 extent, float2 reach) {
    float2 n = exp(-max(extent - p, 0) / reach) - exp(-max(extent + p, 0) / reach);
    return n / sqrt(dot(n, n) + 0.015);
}

// --- Simple shapes ------------------------------------------------------------------------------------------------

static float erf(float x) {
    float t = 1 / (1 + 0.47047 * abs(x));
    return sign(x) * (1 - t * (0.3480242 + t * (-0.0958798 + t * 0.7478556)) * exp(-x * x));
}
static float pill_shadow(float2 p, float2 extent, float blur) {
    float s = max(blur / 2, 0.5), radius = extent.y, end = abs(p.x) - extent.x + radius, d = length(float2(max(end, 0.0), p.y)) - radius;
    float straight = 0.5 - 0.5 * erf(d / (M_SQRT2_F * s)), round = 0.5 - 0.5 * erf((d + 1.5 * s * s / radius) / (M_SQRT2_F * s));
    return mix(straight, (2 * straight + round) / 3, end > 0 ? 1 : saturate(0.5 + 0.5 * end / s));
}
static float4 pill(device const Shape & s, float2 p, float2 extent, float distance, float scale, float2 pixel) {
    float  inside = covered(distance, scale), ring = s.a.x > 0 ? inside - covered(distance + s.a.x, scale) : 0;
    float4 line = s.line * ring, c = line + s.fill * max(inside - line.a, 0.0);
    if (s.a.w <= 0) return c;
    return dithered(over(c, float4(0, 0, 0, pill_shadow(p - float2(0, s.a.z), extent, s.a.y) * s.a.w)), pixel);
}

static float glow(float2 p, float2 extent, float softness) {
    float2 u = p / extent;
    float  d = dot(u, u), k = 0.5 / (softness * softness), end = exp(-k);
    return saturate((exp(-k * d) - end) / (1 - end)) * max(1 - d, 0.0);
}

// Dark glass with a light from above.
static float4 glass(device const Shape & s, float2 p, float2 extent, float distance, float scale) {
    float2 n = pill_normal(p, extent, min(max(min(extent.x, extent.y) * 1.25, 12.0), max(extent * 0.85, 2.0)));
    float  inside = covered(distance, scale), top = saturate(-n.y);
    float3 tint = s.line.a > 0 ? s.line.rgb / largest(s.line.rgb) : 1;

    float  wash = s.b.x * inside * exp(-max(p.y + extent.y, 0.0) / min(extent.y / 2.6, 6.0));
    float  spill = s.a.z * inside * exp(min(distance, 0.0) / (0.36 * s.a.y)) * (0.45 + 0.65 * top);
    float4 c = over(float4(tint * spill, min(0.82 * spill, 0.88)), s.fill * inside + float4(tint * wash, 0.4 * wash));

    float  ring = inside - covered(distance + max(s.a.x, 0.5), scale), slope = dot(n, normalize(float2(0.65, 0.76)));
    float4 line = s.line * (ring * (0.30 + 0.85 * top));
    float  corner = pow(saturate(-slope), 2.1) + pow(saturate(slope), 2.4);
    line.rgb += float3(saturate(-n.x), 0.5 * abs(n.y), saturate(n.x)) * (0.35 * s.a.w * ring * (0.35 + 0.65 * corner));
    return over(line, c);
}

// A quadratic Bézier line. Lines that follow each other do not overlap at the joint.
static float curve(float2 at, float2 a, float2 b, float2 c, float half_width, float scale) {
    float t = 0.5;
    for (int i = 0; i < 5; ++i) {
        float2 speed = 2 * mix(b - a, c - b, t);
        t = saturate(t - dot(mix(mix(a, b, t), mix(b, c, t), t) - at, speed) / (dot(speed, speed) + 1e-5));
    }
    if (t <= 0 || t >= 1) return 0;
    return saturate((half_width - distance(at, mix(mix(a, b, t), mix(b, c, t), t))) * scale / 0.75 + 0.5);
}

// --- Light on glass -----------------------------------------------------------------------------------------------
// `q` is the place in units of the pill's radius, `length` is the straight part from the center to a round end, and
// `depth` is the distance from the edge to the inside in points.

// The two buttons at the ends reflect one light.
static float3 button_light(float2 q, float length, float depth, float band, float4 glow) {
    if (glow.x <= 0) return 0;
    float2 from_left = float2(length + q.x, q.y), from_right = float2(length - q.x, q.y), key = normalize(float2(-0.86, -0.47 + 0.84 * glow.w));
    float2 focus = glow.yz, spot = focus * exp(-1.65 * float2(length_squared(from_left - key), length_squared(from_right - key)));
    float2 tail = float2(from_left.x, from_right.x) - 0.24;
    tail = exp(-0.63 * tail * tail);
    float2 light = glow.x * (((0.030 + 0.085 * focus) * tail + spot * float2(0.32, 0.24)) * band + (0.022 * tail + 0.085 * spot) * exp(-max(depth, 0.0) / 5.1));
    return mix(float3(0.94, 0.96, 1), float3(1, 0.48, 0.51), focus.x) * light.x + float3(0.86, 0.94, 1) * light.y;
}

// The point on the edge at `s`, clockwise from the right end.
static float2 on_edge(float s, float length, float round) {
    float d = s - round * rint(s / round), flat = clamp(abs(d) - M_PI_2_F, 0.0, 2 * length), angle = abs(d) - flat;
    return float2(length - flat + cos(angle), copysign(sin(angle), d));
}
static float spot(float2 q, float2 at, float size) { return exp(-length_squared(q - at) / (size * size)); }

// The color of the light. `power` is its strength, and `lip` is the bright line at the edge.
static float3 rim_color(Rim rim, float3 light, float power, float2 q, float depth, float energy, float onset, float settled, float lip) {
    if (rim == Rim::pearl) return light;
    if (rim == Rim::split || rim == Rim::prism) {  // The edge splits the light: amber outside, blue inside.
        bool   wide = rim == Rim::prism;
        float  d = depth - 0.91 - q.y * (wide ? 0.72 : 0.21), shift = (wide ? 0.56 : 0.28) + 0.15 * energy, width = (wide ? 1.08 : 0.58) + 0.14 * onset;
        float3 bands = bell(float3(d + shift, d, d - shift) / width), tint = mix(float3(1, 0.49, 0.15), float3(0.12, 0.52, 1), smoothstep(-0.52, 0.58, d));
        return mix(light, power * mix(tint, bands, 0.72), settled * (0.42 + 0.39 * energy + 0.15 * onset));
    }
    float skin = lip * (0.32 + 0.68 * energy), focus = bell((q.y + 0.46 - 0.81 * onset) / 0.43);
    if (rim == Rim::grail) {  // Gold, and nearly white where the light is strong.
        const float3 bronze = float3(0.66, 0.225, 0.022), gold = float3(1, 0.52, 0.085), white = float3(1, 0.86, 0.52);
        return power * mix(mix(bronze, gold, 0.45 + 0.55 * bell((depth - 1.25) / 1.52)), white, saturate(skin * (0.30 + 0.70 * focus) + 0.25 * onset * lip));
    }
    const float3 wine = float3(0.63, 0.003, 0.027), red = float3(1, 0.014, 0.044);
    if (rim == Rim::garnet) return power * mix(mix(wine, red, 0.32 + 0.68 * skin), float3(1, 0.53, 0.43), 0.62 * skin * focus);
    if (rim == Rim::sanguine) return power * mix(mix(wine, red, 0.59 + 0.41 * bell((depth - 1.25) / 1.52)), float3(1, 0.39, 0.24), bell((depth - 0.72) / 0.39) * focus * (0.21 + 0.55 * onset));
    float flash = bell((q.y - 0.56 + 1.16 * onset) / 0.61);
    return power * mix(mix(float3(0.91, 0.006, 0.028), float3(1, 0.17, 0.032), flash), float3(1, 0.76, 0.56), skin * flash * 0.85);
}

// A light on the edge of a pill. It runs around the pill, and then it stays at home and follows the voice.
struct Light {
    float4 motion;            // The angle, the dock, the voice, and the onset, as in `RimGlow`.
    Rim    color;
    float4 buttons = 0;
    float  zoom    = 1;       // How far the light goes into the glass.
    bool   left    = false;   // Its home is the left end of the pill, not the right end. The quiet reflection stays at the top left.
};
static float4 rim(Light l, float2 p, float2 extent, float depth, float aa) {
    depth /= l.zoom, aa /= l.zoom;
    float  dock = saturate(l.motion.y), voice = smoothstep(0.03, 0.92, l.motion.z), onset = saturate(l.motion.w), energy = 0.55 * voice + 0.45 * onset;
    float  radius = max(min(extent.x, extent.y), 1.0), flat = max(extent.x - radius, 0.0), length = flat / radius, round = 2 * M_PI_F + 4 * length;
    float2 q = p / radius, home = l.left ? -q : q;
    bool   red = l.color <= Rim::flare, gold = l.color == Rim::grail;
    flat /= l.zoom;

    float at = (l.motion.x / (2 * M_PI_F) - rint(l.motion.x / (2 * M_PI_F))) * round, gap = 0.44 + 0.13 * energy;
    float head = 0.86 * spot(home, on_edge(at, length, round), 0.32 + 0.09 * energy);
    float tail = 0.40 * spot(home, on_edge(at - gap, length, round), 0.45 + 0.12 * energy) + 0.18 * spot(home, on_edge(at - 2 * gap, length, round), 0.59 + 0.15 * energy);

    float away = max(length - home.x, 0.0) / (1 + 0.48 * l.buttons.x), near = exp(-away / (1.28 + 0.48 * energy)), far = exp(-away / (2.25 + 0.70 * energy));
    float apex = exp(-0.54 * q.y * q.y) * smoothstep(length - 0.95, length + 0.95, home.x);
    float hot = mix(head, 0.64 * apex + 0.28 * near, dock), cool = mix(tail, 0.50 * near + 0.14 * far, dock);

    float lip = bell((depth - 0.72) / (0.42 + 0.09 * onset + 0.65 * aa)), bevel = bell((depth - 1.38) / (0.86 + 0.22 * onset + aa));
    float band = (0.88 * lip + 0.36 * bevel) * (1 - smoothstep(2.10, 3.05, depth));
    float start = smoothstep(0.0, 26.0, flat) * (1 - dock) * 0.28;
    float power = band * mix(0.24 + 0.58 * voice + 0.52 * onset + start, 0.26 + 0.42 * voice + 0.56 * onset, dock) * mix(1.26, 0.88, dock);
    hot *= power, cool *= power;

    // A little light inside: in the middle of the first circle, and later behind the right end.
    float circle = (1 - dock) * (1 - smoothstep(0.0, 14.0, flat));
    float middle = (0.001 + 0.022 * (0.52 * voice + 0.48 * onset)) * exp(-1.35 * dot(q, q)) * circle;
    float inner = (0.014 + 0.095 * voice + 0.105 * onset) * exp(-depth / (3.6 + 3.6 * near + 1.8 * energy)) * near * near * 0.58 * dock;
    hot += 0.42 * middle + 0.36 * inner, cool += 0.66 * middle + 0.74 * inner;
    if (l.color == Rim::sanguine || gold) hot += bell((depth - 1.62) / 3.65) * dock * near * near * (0.048 + 0.22 * energy + 0.12 * onset);
    if (l.color == Rim::flare) hot += bell((depth - 1.62) / 2.75) * dock * near * near * (0.048 + 0.22 * energy + 0.12 * onset);
    float3 light = rim_color(l.color, float3(1, 0.996, 0.99) * hot + float3(0.78, 0.90, 1) * cool, hot + cool, q, depth, energy, onset, dock * near, lip);
    if (red) light += float3(0.10, 0.045, 0.023) * head * band * energy * (1 - dock);

    // The quiet reflection at the top left, and the light on the buttons.
    float  reflection = (0.032 + 0.20 * exp(-1.24 * length_squared(q + float2(length + M_SQRT1_2_F, M_SQRT1_2_F)))) * lip + (red || gold ? lip * (0.065 + 0.095 * circle) : 0);
    float3 buttons = button_light(q, length, depth, band, l.buttons);
    float  total = reflection + hot + cool + largest(buttons), knee = total / mix(0.58, 0.82, dock);
    float  gain = smoothstep(-aa, 1.55 * aa, depth) * rsqrt(1 + knee * knee), dark = 0.54 * (1 - smoothstep(0.0, 0.42 + aa, depth));
    float3 glass = red ? float3(1, 0.19, 0.23) : gold ? float3(1, 0.62, 0.22) : float3(0.97, 0.98, 1);
    return float4((glass * reflection + light + buttons) * gain, total * gain + dark * (1 - total * gain));
}

// Clear glass: light from the top left, and a weak reflection at the bottom right.
struct Wall {
    float line, at, width, quiet;  // The bright line at the edge: its strength, place, and width, and the part of it that is everywhere.
    float glow, reach, dark;       // The light behind the line, and the dark line that shows the edge above a bright window.
};
constant Wall kPillWall = { 0.34, 0.75, 0.288, 0.008, 0.065, 1.152, 0.56 }, kIslandWall = { 0.23, 0.9425, 0.456, 0.100, 0.180, 2.304, 0.30 };
static float4 edge(constant Wall & w, float voice, float2 p, float2 extent, float depth, float aa) {
    float2 n = pill_normal(p, extent, min(max(min(extent.x, extent.y) * 0.90, 8.0), max(extent * 0.72, 2.0)));
    const float2 sun = float2(-0.7809, -0.6247);
    float  facing = dot(n, sun), along = dot(p / extent, sun);
    float  key = pow(saturate(facing), 3.4) * smoothstep(0.15, 1.0, along), back = 0.55 * pow(saturate(-facing), 3.8) * smoothstep(0.15, 1.0, -along);
    float  line = bell((depth - w.at) / (w.width + 0.5 * aa)) * w.line * (max(key, back) + w.quiet) * (1 + 0.30 * voice);
    float  spill = w.glow * exp(-depth / w.reach) * (1 - exp(-depth / max(0.35, aa))) * (0.10 + 0.90 * saturate(key + 0.85 * back)) * (1 + 0.45 * voice);
    return float4(float3(line + spill), saturate(w.dark * (1 - smoothstep(0.0, 0.42 + aa, depth)) + line + spill));
}

// The edge of a glass island. The colors cover the clear glass: red light, a quiet amber light in a pause, and a green light for "sent".
static float4 island(device const Shape & s, float2 p, float2 extent, float radius, float depth, float aa) {
    // The light is made for a pill. A tall sheet is a pill with its middle pulled apart: `y` runs as on the pill near the top and the bottom.
    float  open = extent.y / radius - 1, wall = max(extent.y - abs(p.y), 0.0), tall = radius * exp(-wall / radius) * (1 - exp(-3 * abs(p.y) / radius));
    float2 at = float2(p.x, sign(p.y) * mix(min(abs(p.y), radius), tall, smoothstep(0.0, 1.2, open))), pill = float2(extent.x, radius);
    float  reach = 1 - smoothstep(0.1, 1.2, open) * smoothstep(18.0, 92.0, p.y + extent.y);  // On a sheet, the colors stay at the top.
    float  red = s.b.y * reach, amber = s.b.z * reach, green = s.b.w, loose = 1 - saturate(s.a.y), zoom = 1 + 0.22 * loose;

    float  left = 1 - smoothstep(0.0, 64.0, p.x + extent.x - radius);
    float4 light = edge(kIslandWall, 0, at, pill, max(depth, 0.0), aa) * ((1 - red) * (1 - 0.62 * amber * left));
    if (red > 0) light += rim({ s.a, Rim::sanguine, 0, zoom, true }, at, pill, depth, aa) * (red * (1 + 0.30 * loose));
    if (amber > 0) light += rim({ float4(0, 1, 0.34, 0.10), Rim::pearl, 0, 1, true }, at, pill, depth, aa) * float4(1, 0.46, 0.07, 0.8) * (1.1 * amber);
    if (green > 0) light += rim({ float4(0, 1, 0.42, 0.42), Rim::pearl, 0, zoom, true }, at, pill, depth, aa) * float4(0.13, 0.92, 0.42, 0.8) * green;
    return light;
}

// A window stores its colors in sRGB but its alpha as it is. Without more alpha, the weakest light disappears.
static float4 visible(float4 c, float amount, float2 pixel) {
    float3 light = saturate(c.rgb + noise(pixel) * (0.06 + sqrt(saturate(c.rgb)))) * amount;
    float  peak = encoded(largest(light));
    return peak < 0.5 / 255 ? float4(0, 0, 0, saturate(c.a) * amount) : float4(light, max(saturate(c.a) * amount, peak));
}

fragment float4 shape_color(Corner in [[stage_in]], device const Shape * shapes [[buffer(0)]], constant Frame & frame [[buffer(1)]]) {
    device const Shape & s = shapes[in.index];
    float2 at = in.at.xy / frame.scale, extent = s.rect.zw / 2, p = at - s.rect.xy - extent;
    if (any(at < s.clip.xy) || any(at > s.clip.xy + s.clip.zw)) discard_fragment();
    if (s.kind == Kind::glow) return dithered(s.fill * glow(p, extent, s.a.x), in.at.xy);
    if (s.kind == Kind::gradient) return dithered(mix(s.fill, s.line, saturate(p.y / s.rect.w + 0.5)), in.at.xy);
    if (s.kind == Kind::curve) return s.fill * curve(at, s.rect.xy, s.rect.zw, s.a.xy, s.a.z, frame.scale);

    if (s.kind == Kind::island) {
        float  radius = clamp(s.b.x, 1.0, min(extent.x, extent.y)), soft = 0.75 / frame.scale;
        float2 k = abs(p) - extent + radius;
        float  depth = radius - length(max(k, 0)) - min(max(k.x, k.y), 0.0);
        return visible(island(s, p, extent, radius, depth, soft), saturate(0.5 + 0.5 * depth / soft) * s.alpha, in.at.xy);
    }

    float distance = pill_distance(p, extent), depth = max(-distance, 0.0), amount = covered(distance, frame.scale) * s.alpha;
    if (s.kind == Kind::pill) return pill(s, p, extent, distance, frame.scale, in.at.xy);
    if (amount <= 0) discard_fragment();
    if (s.kind == Kind::glass) return dithered(glass(s, p, extent, distance, frame.scale), in.at.xy);
    if (s.kind == Kind::rim) return visible(rim({ s.a, s.rim, s.b }, p, extent, -distance, 0.5 / frame.scale), amount, in.at.xy);
    if (s.kind == Kind::edge) return visible(edge(kPillWall, saturate(s.a.x), p, extent, depth, 0.5 / frame.scale), amount, in.at.xy);
    float3 light = button_light(p / extent.y, extent.x / extent.y - 1, depth, bell((depth - 0.72) / (0.42 + 0.325 / frame.scale)), s.b);
    return visible(float4(light, largest(light)), amount, in.at.xy);
}

// --- Text and pictures ----------------------------------------------------------------------------------------------

// An app icon as a plate above a floor. `p` is the place in units of the picture, and `end` is 1 at the edge of the area.
static float4 plate(texture2d<float> art, float2 p, float2 turn, float end) {
    constexpr sampler soft(filter::linear, address::clamp_to_zero);
    float2 on = p / (1 + 0.42 * dot(p, turn));  // The near side of the plate looks larger,
    on += turn * dot(on, turn) * 0.5;           // and the whole plate looks smaller.
    float2 place = on + 0.5;
    float4 face = art.sample(soft, place), side = art.sample(soft, place - 0.046 * turn) * float4(float3(0.42), 1);

    // A large soft lamp at the top left, a second light at the bottom right, and a bright line at the edge to the lamp.
    float lamp = exp2(-length_squared((on - float2(-0.30, -0.46) - 1.7 * turn) / float2(0.36, 0.22))), across = on.x + 0.57 * on.y - 0.78;
    float line = max(face.a - art.sample(soft, place - float2(0.002, 0.003)).a, 0.0);
    face.rgb += (1 - face.rgb) * (face.a * (0.036 * lamp + 0.046 * exp2(-36 * across * across)) + 0.14 * lamp * line);
    float4 object = over(face, side);

    // The floor has a little of the color of the icon, a shadow, and a reflection that ends soon.
    float3 color = art.sample(soft, float2(0.5)).rgb;
    float2 foot = p - float2(0.025 * turn.x, 0.431);
    float  shadow = 0.63 * exp2(-length_squared(foot / float2(0.296, 0.024))) + 0.21 * exp2(-length_squared(foot / float2(0.40, 0.073)));
    float4 room = float4(color / max(largest(color), 0.14) * 0.023 * exp2(-length_squared((p - float2(0, 0.21)) / float2(0.398, 0.32))) * (1 - shadow), shadow);
    if (foot.y > 0) {
        float4 mirror = 0;
        for (int i = -2; i <= 2; ++i) mirror += art.sample(soft, float2(place.x + i * (0.003 + 0.13 * foot.y), 0.903 - 1.68 * foot.y));
        room = over(mirror * 0.022 * exp2(-29 * foot.y) * smoothstep(0.0, 0.012, foot.y), room);
    }
    return over(object, room * (1 - smoothstep(0.69, 0.98, end)));
}

fragment float4 label_color(Corner in [[stage_in]], device const Shape * shapes [[buffer(0)]], constant Frame & frame [[buffer(1)]], texture2d<float> picture [[texture(0)]]) {
    constexpr sampler soft(filter::linear, address::clamp_to_zero);
    device const Shape & s = shapes[in.index];
    float2 at = in.at.xy / frame.scale, texel = 1 / float2(picture.get_width(), picture.get_height()), place = (in.at.xy - s.rect.xy * frame.scale) * texel;
    if (s.kind == Kind::plate) {
        float2 p = at - s.rect.xy - s.rect.zw / 2;
        return dithered(plate(picture, p / s.a.z, s.a.xy, length(p / s.rect.zw * 2)), in.at.xy);
    }
    float  coverage = picture.sample(soft, place).a;
    // Core Graphics mixes the edges of letters in sRGB, and Metal mixes them in linear light. This power gives light
    // letters on a dark ground the same weight.
    if (s.kind == Kind::text) return s.fill * pow(coverage, s.a.x);

    // The round ends of the pill are a lens. It bends the whole word, makes it larger, and splits its colors.
    float left = s.a.x + 1, right = s.a.x + s.a.z - 1, middle = s.a.y, wing = s.a.w;
    if (at.x < left || at.x > right || abs(at.y - middle) > 13) discard_fragment();
    float y = clamp((at.y - middle) / 19, -1.0, 1.0), bow = y * y, wall = 19 * (1 - sqrt(1 - 0.86 * bow));
    float from_left = at.x - left - wall, from_right = right - at.x - wall;
    float fade = mix(1, smoothstep(1.5, 25.5, from_left), s.b.x) * mix(1, smoothstep(1.0, 8.5 + 9 * wing, from_right), s.b.y);
    float bend_left = s.b.x * saturate(1 - (from_left + 34 * wing) / 46), bend_right = s.b.y * saturate(1 - (from_right + 34 * wing) / 32), bend = max(bend_left, bend_right);

    float2 shift = float2((10.58 + 5 * bow) * bend_left * bend_left - (7.36 + 5 * bow) * bend_right * bend_right, (at.y - middle) * (1 / (1 + 0.54 * bend * bend) - 1)) * frame.scale * texel;
    float  split = 0.22 * bend;
    float3 colors = pow(float3(picture.sample(soft, place + shift * (1 + split)).a, picture.sample(soft, place + shift).a, picture.sample(soft, place + shift * (1 - split)).a), mix(2.05, 0.85, saturate(2 * bend)));
    return float4(s.fill.rgb * colors * (1 - 0.56 * bend_left * bend_left), s.fill.a * largest(colors)) * fade;
}
