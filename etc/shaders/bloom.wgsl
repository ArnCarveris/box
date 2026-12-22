// Bloom: thresholded downsamples into a mip chain, tent upsamples and a history blend; the
// resolve pass adds the first mip to the image (post.wgsl).
#include "include/effect.wgsl"
#include "include/downsample.wgsl"

struct Bloom {
    // threshold, threshold - knee, 2 * knee, 0.25 / knee
    threshold: vec4f,
    // x: firefly clamp, 0 for none, y: blend of the first mip, z: history blend
    params: vec4f,
    // xy: size of a texel of the first mip in uv
    first: vec4f,
};

@group(0) @binding(2) var<uniform> bloom: Bloom;
@group(0) @binding(4) var aux_texture: texture_2d<f32>;
@group(0) @binding(5) var bloom_out: texture_storage_2d<rgba16float, write>;
@group(0) @binding(6) var<uniform> bloom_step: vec4f;

fn soft_threshold(color: vec3f) -> vec3f {
    let brightness = max(color.r, max(color.g, color.b));
    var softness = clamp(brightness - bloom.threshold.y, 0.0, bloom.threshold.z);
    softness = softness * softness * bloom.threshold.w;
    let contribution = max(brightness - bloom.threshold.x, softness);
    return color * (contribution / max(brightness, 1e-5));
}

fn clamp_firefly(color: vec3f) -> vec3f {
    if (bloom.params.x <= 0.0) {
        return color;
    }

    return color * min(1.0, bloom.params.x / max(luminance(color), 1e-5));
}

fn karis(color: vec3f) -> vec3f {
    return color / (1.0 + luminance(color) * 0.25);
}

// Clamp, weight and threshold one pixel of the image before the first downsample filters it.
fn prefilter(color: vec3f) -> vec3f {
    return soft_threshold(karis(clamp_firefly(max(color, vec3f(0.0)))));
}

// The 2x2 pixels around a pixel corner, each clamped, weighted and thresholded.
struct Quad {
    p00: vec3f,
    p10: vec3f,
    p01: vec3f,
    p11: vec3f,
};

fn quad(corner: vec2f, texel: vec2f) -> Quad {
    let uv = corner * texel;
    let r = textureGather(0, input_texture, input_sampler, uv);
    let g = textureGather(1, input_texture, input_sampler, uv);
    let b = textureGather(2, input_texture, input_sampler, uv);
    return Quad(prefilter(vec3f(r.w, g.w, b.w)), prefilter(vec3f(r.z, g.z, b.z)),
        prefilter(vec3f(r.x, g.x, b.x)), prefilter(vec3f(r.y, g.y, b.y)));
}

// Sum of a quad, its left and top pixels weighted with w0 and its right and bottom ones with w1.
fn quad_sum(q: Quad, w0: vec2f, w1: vec2f) -> vec3f {
    return q.p00 * (w0.x * w0.y) + q.p10 * (w1.x * w0.y) + q.p01 * (w0.x * w1.y) +
        q.p11 * (w1.x * w1.y);
}

fn tent(t: texture_2d<f32>, uv: vec2f) -> vec3f {
    let s = 1.0 / vec2f(textureDimensions(t, 0));
    var sum = textureSampleLevel(t, input_sampler, uv, 0.0).rgb * 4.0;
    sum += textureSampleLevel(t, input_sampler, uv + vec2f(-s.x, 0.0), 0.0).rgb * 2.0;
    sum += textureSampleLevel(t, input_sampler, uv + vec2f(s.x, 0.0), 0.0).rgb * 2.0;
    sum += textureSampleLevel(t, input_sampler, uv + vec2f(0.0, -s.y), 0.0).rgb * 2.0;
    sum += textureSampleLevel(t, input_sampler, uv + vec2f(0.0, s.y), 0.0).rgb * 2.0;
    sum += textureSampleLevel(t, input_sampler, uv + vec2f(-s.x, -s.y), 0.0).rgb;
    sum += textureSampleLevel(t, input_sampler, uv + vec2f(s.x, -s.y), 0.0).rgb;
    sum += textureSampleLevel(t, input_sampler, uv + vec2f(-s.x, s.y), 0.0).rgb;
    sum += textureSampleLevel(t, input_sampler, uv + vec2f(s.x, s.y), 0.0).rgb;
    return sum / 16.0;
}

// Weight of the cubic B-spline at a distance in texels, 0 from 2 texels on.
fn bspline_weight(d: f32) -> f32 {
    let x = abs(d);
    if (x < 1.0) {
        return 2.0 / 3.0 - x * x * (1.0 - 0.5 * x);
    }

    let r = max(2.0 - x, 0.0);
    return r * r * r / 6.0;
}

var<workgroup> bloom_quads: array<Quad, 100>;

fn bloom_prefetch(origin: vec2u, thread: u32, side: u32) {
    let texel = 1.0 / vec2f(textureDimensions(input_texture, 0));
    let start = vec2f(origin * 2u) - f32(side - 9u);
    for (var i = thread; i < side * side; i += 64u) {
        let offset = vec2f(f32(i % side), f32(i / side));
        bloom_quads[i] = quad(start + 2.0 * offset, texel);
    }
    workgroupBarrier();
}

fn downsample_first_at(index: u32) -> vec3f {
    let a = array<f32, 6>(0.125, 0.125, 0.25, 0.25, 0.125, 0.125);
    let b = array<f32, 6>(0.0, 0.25, 0.25, 0.25, 0.25, 0.0);
    var sum = vec3f(0.0);
    for (var y = 0; y < 6; y += 2) {
        for (var x = 0; x < 6; x += 2) {
            let q = bloom_quads[index + u32(5 * y + x / 2)];
            let a0 = vec2f(a[x], a[y]);
            let a1 = vec2f(a[x + 1], a[y + 1]);
            let b0 = vec2f(b[x], b[y]);
            let b1 = vec2f(b[x + 1], b[y + 1]);
            sum += (quad_sum(q, a0, a1) + quad_sum(q, b0, b1)) * 0.5;
        }
    }

    return sum;
}

fn downsample_first_tent_at(index: u32) -> vec3f {
    let outer = vec2f(0.125);
    let inner = vec2f(0.375);
    var sum = quad_sum(bloom_quads[index], outer, inner);
    sum += quad_sum(bloom_quads[index + 1u], vec2f(0.375, 0.125),
        vec2f(0.125, 0.375));
    sum += quad_sum(bloom_quads[index + 9u], vec2f(0.125, 0.375),
        vec2f(0.375, 0.125));
    sum += quad_sum(bloom_quads[index + 10u], inner, outer);
    return sum;
}

fn downsample_fit_at(uv: vec2f) -> vec3f {
    // Every texel of the input weighted with the B-spline at its distance in texels of the
    // first mip, 1 to 2 input texels each. Two texels next to each other are one bilinear tap
    // between them, so a tap reads 2x2 texels.
    let size = vec2f(textureDimensions(input_texture, 0));
    let ratio = size * bloom.first.xy;
    let center = uv * size;
    let lo = ceil(center - 2.0 * ratio - 0.5);
    let hi = floor(center + 2.0 * ratio - 0.5);
    var sum = vec3f(0.0);
    var total = 0.0;
    for (var y = lo.y; y <= hi.y; y += 2.0) {
        let y0 = bspline_weight((y + 0.5 - center.y) / ratio.y);
        let y1 = bspline_weight((y + 1.5 - center.y) / ratio.y);
        let wy = y0 + y1;
        for (var x = lo.x; x <= hi.x; x += 2.0) {
            let x0 = bspline_weight((x + 0.5 - center.x) / ratio.x);
            let x1 = bspline_weight((x + 1.5 - center.x) / ratio.x);
            let w = (x0 + x1) * wy;
            if (w > 0.0) {
                let p = vec2f(x + 0.5 + x1 / (x0 + x1), y + 0.5 + y1 / wy);
                sum += textureSampleLevel(input_texture, input_sampler, p / size, 0.0).rgb * w;
                total += w;
            }
        }
    }

    return sum / max(total, 1e-5);
}

fn bloom_texel(id: vec3u) -> vec2f {
    return vec2f(id.xy) + 0.5;
}

fn bloom_inside(id: vec3u) -> bool {
    return all(id.xy < textureDimensions(bloom_out));
}

fn bloom_uv(id: vec3u) -> vec2f {
    return bloom_texel(id) / vec2f(textureDimensions(bloom_out));
}

@compute @workgroup_size(8, 8) fn downsample_first(@builtin(global_invocation_id) id: vec3u,
    @builtin(local_invocation_id) local: vec3u, @builtin(local_invocation_index) thread: u32)
{
    bloom_prefetch(id.xy - local.xy, thread, 10u);
    if (bloom_inside(id)) {
        let value = downsample_first_at(local.y * 10u + local.x);
        textureStore(bloom_out, id.xy, vec4f(value, 1.0));
    }
}

@compute @workgroup_size(8, 8) fn downsample_first_tent(
    @builtin(global_invocation_id) id: vec3u, @builtin(local_invocation_id) local: vec3u,
    @builtin(local_invocation_index) thread: u32)
{
    bloom_prefetch(id.xy - local.xy, thread, 9u);
    if (bloom_inside(id)) {
        let value = downsample_first_tent_at(local.y * 9u + local.x);
        textureStore(bloom_out, id.xy, vec4f(value, 1.0));
    }
}

@compute @workgroup_size(8, 8) fn downsample(@builtin(global_invocation_id) id: vec3u) {
    if (bloom_inside(id)) {
        let stride = 1.0 / vec2f(textureDimensions(input_texture, 0));
        textureStore(bloom_out, id.xy, vec4f(
            downsample13(input_texture, input_sampler, bloom_uv(id), stride, true), 1.0));
    }
}

@compute @workgroup_size(8, 8) fn downsample_fit(@builtin(global_invocation_id) id: vec3u) {
    if (bloom_inside(id)) {
        textureStore(bloom_out, id.xy, vec4f(downsample_fit_at(bloom_uv(id)), 1.0));
    }
}

@compute @workgroup_size(8, 8) fn upsample(@builtin(global_invocation_id) id: vec3u) {
    if (bloom_inside(id)) {
        let below = textureLoad(aux_texture, id.xy, 0).rgb;
        let glow = tent(input_texture, bloom_uv(id)) * bloom_step.x;
        textureStore(bloom_out, id.xy, vec4f(below + glow, 1.0));
    }
}

@fragment fn history(v: FullscreenOut) -> @location(0) vec4f {
    let current = textureSampleLevel(input_texture, input_sampler, v.uv, 0.0).rgb;
    let previous = textureSampleLevel(aux_texture, input_sampler, v.uv, 0.0).rgb;
    return vec4f(mix(current, previous, bloom.params.z), 1.0);
}
