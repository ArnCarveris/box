struct FrustumLine {
    a: vec4f,
    b: vec4f,
    color: vec3f,
    radius: f32,
};

struct Frustum {
    clip_from_local: mat4x4f,
    viewport: vec4f,
    lines: array<FrustumLine, 24>,
};

const GUARD: f32 = 1.2;

@group(0) @binding(0) var<uniform> frustum: Frustum;

struct FrustumOut {
    @builtin(position) pos: vec4f,
    @location(0) offset: vec2f,
    @location(1) @interpolate(flat) length: f32,
    @location(2) @interpolate(flat) color: vec3f,
    @location(3) @interpolate(flat) radius: f32,
};

fn clip_range(range: vec2f, da: f32, db: f32) -> vec2f {
    if (da < 0.0 && db < 0.0) {
        return vec2f(1.0, 0.0);
    }

    if (da < 0.0) {
        return vec2f(max(range.x, da / (da - db)), range.y);
    }

    if (db < 0.0) {
        return vec2f(range.x, min(range.y, da / (da - db)));
    }

    return range;
}

@vertex fn vs(@builtin(vertex_index) i: u32, @builtin(instance_index) instance: u32) ->
    FrustumOut
{
    let l = frustum.lines[instance];
    let a = frustum.clip_from_local * l.a;
    let b = frustum.clip_from_local * l.b;
    var range = vec2f(0.0, 1.0);
    range = clip_range(range, a.w - a.z, b.w - b.z);
    range = clip_range(range, GUARD * a.w + a.x, GUARD * b.w + b.x);
    range = clip_range(range, GUARD * a.w - a.x, GUARD * b.w - b.x);
    range = clip_range(range, GUARD * a.w + a.y, GUARD * b.w + b.y);
    range = clip_range(range, GUARD * a.w - a.y, GUARD * b.w - b.y);

    var o: FrustumOut;
    o.pos = vec4f(0.0, 0.0, -1.0, 1.0);
    let c0 = mix(a, b, range.x);
    let c1 = mix(a, b, range.y);
    if (range.x > range.y || c0.w <= 0.0 || c1.w <= 0.0) {
        return o;
    }

    let half_size = frustum.viewport.xy * 0.5;
    let p0 = c0.xyz / c0.w;
    let p1 = c1.xyz / c1.w;
    let delta = (p1.xy - p0.xy) * half_size;
    let len = length(delta);
    let along = select(vec2f(1.0, 0.0), delta / max(len, 1e-6), len > 1e-3);
    let across = vec2f(-along.y, along.x);
    let end = i == 1u || i == 2u || i == 4u;
    let side = select(-1.0, 1.0, i == 2u || i == 4u || i == 5u);
    let pad = l.radius + 1.0;
    let base = select(p0, p1, end);
    let shift = along * select(-pad, pad, end) + across * side * pad;
    o.pos = vec4f(base.xy + shift / half_size, clamp(base.z, 0.0, 1.0), 1.0);
    o.offset = vec2f(select(-pad, len + pad, end), side * pad);
    o.length = len;
    o.color = l.color;
    o.radius = l.radius;
    return o;
}

@fragment fn fs(in: FrustumOut) -> @location(0) vec4f {
    let beyond = in.offset.x - clamp(in.offset.x, 0.0, in.length);
    let alpha = saturate(in.radius + 0.5 - length(vec2f(beyond, in.offset.y)));
    return vec4f(in.color * alpha, alpha);
}
