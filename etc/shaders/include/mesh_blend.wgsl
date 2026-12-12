#pragma once

#include "blend_group.wgsl"

#ifndef BOX_DEPTH_ONLY
struct BlendFragment {
    uv: vec2f,
    gx: vec2f,
    gy: vec2f,
    px: vec3f,
    py: vec3f,
    w: vec4f,
    tiled: u32,
    slice: vec4u,
    cell: vec4u,
    f: vec2f,
    tx: vec2f,
    ty: vec2f,
    edge: f32,
    albedo: vec4f,
};

#include "tile_terrain.wgsl"

// The mask of a fragment at uv: the mask image.
fn blend_mask_at(uv: vec2f, gx: vec2f, gy: vec2f) -> vec4f {
    return textureSampleGrad(blend_mask, material_sampler, uv, gx, gy);
}

fn blend_slice(b: BlendFragment, k: u32) -> u32 {
    return select(k, b.slice[k], b.tiled != 0u);
}

fn blend_at(b: BlendFragment, k: u32, cols: f32) -> vec2f {
    let t = blending.transforms[k];
    return select(b.uv * t.xy + t.zw, tile_at(b, b.cell[k], cols), b.tiled != 0u);
}

fn blend_lx(b: BlendFragment, k: u32) -> vec2f {
    return select(b.gx * blending.transforms[k].xy, b.tx, b.tiled != 0u);
}

fn blend_ly(b: BlendFragment, k: u32) -> vec2f {
    return select(b.gy * blending.transforms[k].xy, b.ty, b.tiled != 0u);
}

@diagnostic(off, derivative_uniformity)
fn blend_fragment(f: VertexOut) -> BlendFragment {
    var o: BlendFragment;
    o.uv = f.uv.xy;
    if (vo_scalars(f).w != 0.0) {
        o.uv = mapping_uv(f.object, f.object_normal.xyz, f.uv.xy);
    }
    o.gx = dpdx(o.uv);
    o.gy = dpdy(o.uv);
    o.px = dpdx(f.world);
    o.py = dpdy(f.world);
    o.tiled = blending.flags & BLEND_TILES;
    if (o.tiled != 0u) {
        blend_tiles(&o);
    } else {
        o.w = blend_height_weights(blend_heights, material_sampler, blending,
            blend_weights(blend_mask_at(o.uv, o.gx, o.gy), blending), o.uv, o.gx, o.gy);
    }
    return o;
}

fn blend_fragment_albedo(b: BlendFragment) -> vec4f {
    if (b.tiled != 0u) {
        return b.albedo;
    }
    var albedo = vec4f(0.0);
    for (var k = 0u; k < 4u; k++) {
        if (b.w[k] <= 0.0) {
            continue;
        }
        let t = blending.transforms[k];
        albedo += b.w[k] * textureSampleGrad(blend_albedo, material_sampler, b.uv * t.xy + t.zw,
            k, b.gx * t.xy, b.gy * t.xy);
    }
    return albedo;
}

fn blend_maps(geometric: vec3f, b: BlendFragment, albedo: vec4f, front: bool) -> Layers {
    var o: Layers;
    o.albedo = albedo;
    o.emissive = vec3f(0.0);
    o.orm = vec3f(0.0);
    o.frame = cotangent_frame_grad(geometric, b.px, b.py, b.gx, b.gy);
    o.normal = geometric;
    if (!front) {
        return o;
    }
    o.emissive = emissive_grad(b.uv, b.gx, b.gy);
    let cols = tile_cols();
    var m = vec3f(0.0);
    for (var k = 0u; k < 4u; k++) {
        if (b.w[k] <= 0.0) {
            continue;
        }
        let at = blend_at(b, k, cols);
        let s = blend_slice(b, k);
        let lx = blend_lx(b, k);
        let ly = blend_ly(b, k);
        o.orm += b.w[k] * textureSampleGrad(blend_orm, material_sampler, at, s, lx, ly).rgb;
        m += b.w[k] * (textureSampleGrad(blend_normal, material_sampler, at, s, lx, ly).xyz *
            2.0 - 1.0);
    }
    o.normal = perturb(geometric, o.frame,
        select(vec3f(0.0, 0.0, 1.0), normalize(m), dot(m, m) > 1e-12));
    return o;
}

fn blend_layers(f: VertexOut, geometric: vec3f, front: bool) -> Layers {
    let b = blend_fragment(f);
    var albedo = vec4f(0.0);
    if (front || kind.alpha_cutout != 0u) {
        albedo = blend_fragment_albedo(b);
    }
    return blend_maps(geometric, b, albedo, front);
}
#endif
