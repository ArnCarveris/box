// The texture layers of a fragment of the mesh and terrain shaders without a TextureBlend: its
// UVs, its planar projection (TextureMapping with a blend of 0) or its triplanar mapping, and the
// tangent frame of its normal map. The includer includes mesh_common.wgsl first.
#pragma once

// Tangent frame from the screen derivatives of the position and the UVs (cotangent frame), its
// tangent and bitangent scaled by the same factor, the longer of the two of unit length. The
// framebuffer y of dpdy points down, which negates both derivative axes of the frame. degenerate
// is set where the UV derivatives give no frame. It reads dpdx and dpdy, so it is called where
// every fragment of a quad takes the same path (hard_layers).
struct Frame {
    tangent: vec3f,
    bitangent: vec3f,
    degenerate: bool,
};

@diagnostic(off, derivative_uniformity)
fn cotangent_frame(n: vec3f, p: vec3f, uv: vec2f) -> Frame {
    return cotangent_frame_grad(n, dpdx(p), dpdy(p), dpdx(uv), dpdy(uv));
}

fn cotangent_frame_grad(n: vec3f, dp1: vec3f, dp2: vec3f, duv1: vec2f, duv2: vec2f) -> Frame {
    let dp2perp = cross(dp2, n);
    let dp1perp = cross(n, dp1);
    let t = dp2perp * duv1.x + dp1perp * duv2.x;
    let b = dp2perp * duv1.y + dp1perp * duv2.y;
    let len2 = max(dot(t, t), dot(b, b));
    let scale = inverseSqrt(max(len2, 1e-20));
    return Frame(-t * scale, b * scale, len2 < 1e-20);
}

// A tangent space normal whose y points up the image, toward smaller v, in the cotangent frame
// of the normal n.
fn perturb(n: vec3f, frame: Frame, m: vec3f) -> vec3f {
    let tangent = mat3x3f(frame.tangent, frame.bitangent, n);
    return select(normalize(tangent * m), n, frame.degenerate);
}

struct Layers {
    albedo: vec4f,
    emissive: vec3f,
    orm: vec3f,
    normal: vec3f,
    frame: Frame,
};

// The emissive and ORM layers at uv with explicit gradients.
fn emissive_grad(uv: vec2f, gx: vec2f, gy: vec2f) -> vec3f {
    return textureSampleGrad(emissive_map, material_sampler, uv, gx, gy).rgb;
}

fn orm_grad(uv: vec2f, gx: vec2f, gy: vec2f) -> vec3f {
    return textureSampleGrad(orm_map, material_sampler, uv, gx, gy).rgb;
}

#ifdef BOX_PARALLAX
// Height map of the material (PbrTextures.height), its red the height, 1 at the surface and 0
// the depth of its ParallaxOcclusion below it; white without one.
@group(1) @binding(18) var height_map: texture_2d<f32>;

// Fewest steps of the march (BOX_RENDER_PARALLAX_STEPS_MIN).
const PARALLAX_STEPS_MIN: f32 = 4.0;

// Texels of the sampled level of the height map the ray crosses per step of the march.
const PARALLAX_STEP_REACH: f32 = 2.0;

// Most halvings of the step in which the ray meets the height field, which stop once the step
// is below half a texel of the sampled level.
const PARALLAX_REFINE: f32 = 6.0;

// Anisotropic samples of the material samplers by default (AnisotropyDefault): the level of the
// height map is that of the layers, the longer axis of the footprint over this many samples.
const PARALLAX_ANISOTROPY: f32 = 4.0;

// Cosine between the view and the normal at which the parallax has faded out, and from which it
// is full.
const PARALLAX_GRAZING_START: f32 = 0.05;
const PARALLAX_GRAZING_END: f32 = 0.15;

// Texels of the sampled level the ray crosses below which the fragment does not march.
const PARALLAX_MIN_REACH: f32 = 0.5;

// Gradients of u and v over the plane of the surface with normal n, from the screen derivatives
// of the position (dp1, dp2) and of the UVs (duv1, duv2): a displacement d in the plane moves
// the UVs by (dot(u, d), dot(v, d)).
struct UvGradient {
    u: vec3f,
    v: vec3f,
};

fn uv_gradient(n: vec3f, dp1: vec3f, dp2: vec3f, duv1: vec2f, duv2: vec2f) -> UvGradient {
    let dp2perp = cross(dp2, n);
    let dp1perp = cross(n, dp1);
    let det = dot(dp1, dp2perp);
    let inv = select(0.0, 1.0 / det, abs(det) > 1e-30);
    return UvGradient((dp2perp * duv1.x + dp1perp * duv2.x) * inv,
        (dp2perp * duv1.y + dp1perp * duv2.y) * inv);
}

fn uv_along(g: UvGradient, d: vec3f) -> vec2f {
    return vec2f(dot(g.u, d), dot(g.v, d));
}

// World displacement along the surface with normal n of the view ray of a fragment from the
// surface down to the depth of its ParallaxOcclusion, faded at grazing angles and with the
// distance.
fn parallax_travel(f: VertexOut, n: vec3f) -> vec3f {
    let to_eye = view.camera.xyz - f.world;
    let distance = length(to_eye);
    let back = vec3f(view.view[0].z, view.view[1].z, view.view[2].z);
    let v = select(to_eye / max(distance, 1e-6), normalize(back), view.lights.w == 1u);
    let ndv = dot(n, v);
    var fade = smoothstep(PARALLAX_GRAZING_START, PARALLAX_GRAZING_END, ndv);
    if (f.parallax.z > 0.0) {
        fade *= 1.0 - smoothstep(0.75 * f.parallax.z, f.parallax.z, distance);
    }
    return -(v - n * ndv) / max(ndv, PARALLAX_GRAZING_START) * f.parallax.x * fade;
}

fn parallax_height(uv: vec2f, lod: f32) -> f32 {
    return textureSampleLevel(height_map, material_sampler, uv, lod).r;
}

// Level of detail of the height map for a footprint with the UV gradients gx and gy, that at
// which the layers sample it: the shorter axis, or the longer over PARALLAX_ANISOTROPY samples.
fn parallax_lod(gx: vec2f, gy: vec2f) -> f32 {
    let size = vec2f(textureDimensions(height_map));
    let a = length(gx * size);
    let b = length(gy * size);
    return max(log2(max(max(min(a, b), max(a, b) / PARALLAX_ANISOTROPY), 1e-6)), 0.0);
}

// Fraction of travel, the UVs the ray moves by down to height 0, at which the ray from uv meets
// the height field, sampled at the level of parallax_lod: steps of PARALLAX_STEP_REACH texels of
// that level, between PARALLAX_STEPS_MIN and steps, sampled four at a time so their fetches
// overlap, then halvings of the step it crossed in down to half a texel and the secant of the
// last one; it meets height 0 at the end at the latest. 0 for a ray that crosses less than
// PARALLAX_MIN_REACH texels.
fn parallax_march(uv: vec2f, travel: vec2f, gx: vec2f, gy: vec2f, steps: f32) -> f32 {
    let lod = parallax_lod(gx, gy);
    let reach = length(travel * vec2f(textureDimensions(height_map))) * exp2(-lod);
    var gap_lo = 1.0 - parallax_height(uv, lod);
    if (reach < PARALLAX_MIN_REACH || gap_lo <= 0.0) {
        return 0.0;
    }
    let n = clamp(ceil(reach / PARALLAX_STEP_REACH), PARALLAX_STEPS_MIN, steps);
    let dt = 1.0 / n;
    var lo = 0.0;
    var hi = 1.0;
    var gap_hi = 0.0;
    var hit = false;
    for (var i = 0.0; i < n && !hit; i += 4.0) {
        let t = min((vec4f(1.0, 2.0, 3.0, 4.0) + i) * dt, vec4f(1.0));
        let gap = vec4f(1.0) - t - vec4f(parallax_height(uv + travel * t.x, lod),
            parallax_height(uv + travel * t.y, lod), parallax_height(uv + travel * t.z, lod),
            parallax_height(uv + travel * t.w, lod));
        for (var k = 0u; k < 4u && !hit; k++) {
            if (gap[k] <= 0.0) {
                hi = t[k];
                gap_hi = gap[k];
                hit = true;
            } else {
                lo = t[k];
                gap_lo = gap[k];
            }
        }
    }
    let halvings = clamp(ceil(log2(2.0 * reach / n)), 0.0, PARALLAX_REFINE);
    for (var k = 0.0; k < halvings; k += 1.0) {
        let t = 0.5 * (lo + hi);
        let gap = 1.0 - parallax_height(uv + travel * t, lod) - t;
        if (gap <= 0.0) {
            hi = t;
            gap_hi = gap;
        } else {
            lo = t;
            gap_lo = gap;
        }
    }
    return lo + (hi - lo) * gap_lo / max(gap_lo - gap_hi, 1e-6);
}

// The layers of a ParallaxOcclusion fragment without a triplanar blend at uv, as hard_layers
// samples them, moved to where the view ray meets the height field. The gradients and the
// tangent frame are those of uv, so the mip level and the frame do not jump at the steps of the
// height field.
@diagnostic(off, derivative_uniformity)
fn parallax_layers(f: VertexOut, geometric: vec3f, uv: vec2f) -> Layers {
    let gx = dpdx(uv);
    let gy = dpdy(uv);
    let dx = dpdx(f.world);
    let dy = dpdy(f.world);
    let travel = uv_along(uv_gradient(geometric, dx, dy, gx, gy), parallax_travel(f, geometric));
    let at = uv + travel * parallax_march(uv, travel, gx, gy, f.parallax.y);
    var o: Layers;
    o.albedo = textureSampleGrad(albedo_map, material_sampler, at, gx, gy);
    o.emissive = emissive_grad(at, gx, gy);
    o.orm = orm_grad(at, gx, gy);
    let m = textureSampleGrad(normal_map, material_sampler, normal_uv(f, at), gx, gy).xyz * 2.0 -
        1.0;
    o.frame = cotangent_frame_grad(geometric, dx, dy, gx, gy);
    o.normal = perturb(geometric, o.frame, m);
    return o;
}

#ifdef BOX_TRIPLANAR
// Offsets of the UVs of the x, y and z projections of a triplanar ParallaxOcclusion fragment:
// the ray is marched in the dominant projection, and the displacement along the surface at which
// it meets the height field moves the others. Zero without a ParallaxOcclusion.
@diagnostic(off, derivative_uniformity)
fn parallax_planes(f: VertexOut, geometric: vec3f) -> mat3x2f {
    let normal = f.object_normal.xyz;
    let s = mapping_signs(normal);
    var planes = mapping_planes(f.object, s);
    var gx = mapping_planes(dpdx(f.object), s);
    var gy = mapping_planes(dpdy(f.object), s);
    let dx = dpdx(f.world);
    let dy = dpdy(f.world);
    var o = mat3x2f();
    if (f.parallax.x > 0.0) {
        let k = mapping_axis(normal);
        let travel = parallax_travel(f, geometric);
        let full = uv_along(uv_gradient(geometric, dx, dy, gx[k], gy[k]), travel);
        let moved = travel * parallax_march(planes[k] + f.uv.xy, full, gx[k], gy[k],
            f.parallax.y);
        for (var j = 0u; j < 3u; j++) {
            o[j] = uv_along(uv_gradient(geometric, dx, dy, gx[j], gy[j]), moved);
        }
    }
    return o;
}
#endif
#endif

#ifdef BOX_TRIPLANAR
// The layers of a fragment with a triplanar mapping of its PbrTextures: object its position and
// normal its normal in object space, offset the offset of the mapping, normal_offset that of the
// UVs of the normal map (TextureScroll.normal_velocity), blend the blend of the TextureMapping
// and rotation the rotation of the object into the world. Explicit gradients from the
// derivatives of object, so a quad that straddles a change of the dominant axis keeps its mip
// level. The world normals of the projections blend; the frame is that of the dominant
// projection. shifts moves the UVs of each projection (parallax_planes). Only called where every
// fragment of a quad takes the same path, so the derivatives taken here hold.
@diagnostic(off, derivative_uniformity)
fn triplanar_layers(object: vec4f, normal: vec3f, offset: vec2f, normal_offset: vec2f,
    blend: f32, rotation: vec4f, geometric: vec3f, shifts: mat3x2f) -> Layers
{
    let dx = dpdx(object);
    let dy = dpdy(object);
    let w = mapping_weights(normal, blend);
    let s = mapping_signs(normal);
    let dominant = mapping_axis(normal);
    var planes = mapping_planes(object, s);
    var gx = mapping_planes(dx, s);
    var gy = mapping_planes(dy, s);
    var o: Layers;
    o.albedo = vec4f(0.0);
    o.emissive = vec3f(0.0);
    o.orm = vec3f(0.0);
    var sum = vec3f(0.0);
    for (var k = 0u; k < 3u; k++) {
        if (w[k] == 0.0) {
            continue;
        }
        let uv = planes[k] + offset + shifts[k];
        o.albedo += w[k] * textureSampleGrad(albedo_map, material_sampler, uv, gx[k], gy[k]);
        o.emissive += w[k] * emissive_grad(uv, gx[k], gy[k]);
        o.orm += w[k] * orm_grad(uv, gx[k], gy[k]);
        let m = textureSampleGrad(normal_map, material_sampler, uv + normal_offset, gx[k],
            gy[k]).xyz * 2.0 - 1.0;
        let tangent = tangent_along(quat_rotate(rotation, mapping_tangent(k, s)), geometric);
        let bitangent = tangent_along(quat_rotate(rotation, mapping_bitangent(k)), geometric);
        sum += w[k] * (tangent * m.x + bitangent * m.y + geometric * m.z);
        if (k == dominant) {
            o.frame = Frame(tangent, bitangent, false);
        }
    }
    o.normal = select(geometric, normalize(sum), dot(sum, sum) > 1e-12);
    return o;
}
#endif

// The layers of a fragment without a triplanar blend. Only called when vo_scalars(f).w (flat) is
// at most 1, the same for every fragment of a quad, so the implicit derivatives hold.
@diagnostic(off, derivative_uniformity)
fn hard_layers(f: VertexOut, geometric: vec3f) -> Layers {
    var uv = f.uv.xy;
    if (vo_scalars(f).w != 0.0) {
        uv = mapping_uv(f.object, f.object_normal.xyz, f.uv.xy);
    }
#ifdef BOX_PARALLAX
    if (f.parallax.x > 0.0) {
        return parallax_layers(f, geometric, uv);
    }
#endif
    var o: Layers;
    o.albedo = textureSample(albedo_map, material_sampler, uv);
    o.emissive = textureSample(emissive_map, material_sampler, uv).rgb;
    o.orm = textureSample(orm_map, material_sampler, uv).rgb;
    let m = textureSample(normal_map, material_sampler, normal_uv(f, uv)).xyz * 2.0 - 1.0;
    o.frame = cotangent_frame(geometric, f.world, uv);
    o.normal = perturb(geometric, o.frame, m);
    return o;
}
