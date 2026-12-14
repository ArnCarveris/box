// Forward pass of the meshes without a triplanar TextureMapping, Sheen, ClearCoat,
// SpecularAnisotropy, DiffuseTransmission or Transmission, which mesh_extended.wgsl draws
// (box_draws_extended). It shades the metallic roughness base of the material: a GGX
// specular and a Lambert diffuse lobe.
#include "include/mesh_common.wgsl"
#include "include/mesh_indirect.wgsl"
#include "include/mesh_direct.wgsl"
#include "include/mesh_surface.wgsl"
#include "include/mesh_blend.wgsl"
#include "include/mesh_shade.wgsl"
#ifdef BOX_TEXTURE_LAYERS
#include "include/mesh_layers.wgsl"
#endif

// The texture layers apply on front faces; a back face keeps the material constants, is
// unoccluded and faces the camera, and its geometric normal is negated.
fn surface(f: VertexOut, front: bool) -> Surface {
    let geometric = normalize(f.normal);
    return surface_of(f, front, geometric, hard_layers(f, geometric));
}

fn surface_of(f: VertexOut, front: bool, geometric: vec3f, layers: Layers) -> Surface {
    var s: Surface;
    s.albedo = f.color.rgb;
    s.alpha = f.color.a;
    s.metallic = clamp(f.uv.z, 0.0, 1.0);
    s.roughness = clamp(f.uv.w, MIN_ROUGHNESS, 1.0);
    s.occlusion = 1.0;
    s.emissive = vo_emissive(f);
    s.normal = -geometric;
    s.geometric = -geometric;
    if (front && !vo_textured(f)) {
        s.normal = geometric;
        s.geometric = geometric;
    } else if (front) {
        s.albedo *= layers.albedo.rgb;
        s.alpha *= layers.albedo.a;
        s.metallic = clamp(f.uv.z * layers.orm.b, 0.0, 1.0);
        s.roughness = clamp(f.uv.w * layers.orm.g, MIN_ROUGHNESS, 1.0);
        s.occlusion = layers.orm.r;
        s.emissive *= layers.emissive;
        s.normal = layers.normal;
        s.geometric = geometric;
    } else if (kind.alpha_cutout != 0u) {
        s.alpha *= layers.albedo.a;
    }

    return s;
}

// The indirect light of a fragment (mesh_shade.wgsl).
fn surface_indirect(world: vec3f, n: vec3f, spec: vec3f, roughness: f32, cluster: u32)
    -> Indirect {
    return indirect_light(world, n, spec, roughness, cluster);
}

fn lit(f: VertexOut, shaded: Surface) -> vec4f {
    range_fragment(f);
    planet_fragment(f);
    var s = shaded;
    area_fragment(f.world, s.geometric);
    s.occlusion *= vo_occlusion(f);
    if (kind.blend_mode == 0u) {
        s.occlusion = min(s.occlusion, view_occlusion(f.pos));
    }

    let v = normalize(view.camera.xyz - f.world);
    let reflected = shade(s, v, f.world);
    var color = area_fogged(reflected.diffuse + reflected.specular, s.alpha, f.world);
    if (scene_aerial && view.aerial.w > 0.0) {
        color = aerial_perspective(color, s.alpha, f.pos, f.world);
    }

    if (view.fog_grid.w > 0.0) {
        color = fog_blended(color, s.alpha, f.pos, f.world);
    }

    return output(color, s.alpha);
}

@fragment fn fs(f: VertexOut, @builtin(front_facing) front: bool) -> @location(0) vec4f {
    return lit(f, surface(f, front));
}

@fragment fn fs_cutout(f: VertexOut, @builtin(front_facing) front: bool) -> @location(0) vec4f {
    let s = surface(f, front);
    if (cut_out(f, s.alpha)) {
        discard;
    }

    return lit(f, s);
}

@fragment fn fs_blend(f: VertexOut, @builtin(front_facing) front: bool) -> @location(0) vec4f {
    let geometric = normalize(f.normal);
    return lit(f, surface_of(f, front, geometric, blend_layers(f, geometric, front)));
}

@fragment fn fs_blend_cutout(f: VertexOut, @builtin(front_facing) front: bool)
    -> @location(0) vec4f
{
    let geometric = normalize(f.normal);
    let b = blend_fragment(f);
    let albedo = blend_fragment_albedo(b);
    if (cut_out(f, f.color.a * albedo.a)) {
        discard;
    }

    return lit(f, surface_of(f, front, geometric, blend_maps(geometric, b, albedo, front)));
}

#ifdef BOX_TEXTURE_LAYERS
// The surface after the TextureLayers of the batch, whose maps are slices of maps from first. A
// back face keeps its surface; the layers do not change the alpha.
fn layered(f: VertexOut, front: bool, s: Surface, maps: texture_2d_array<f32>, first: u32,
    low: f32) -> Surface {
    var o = s;
    let l = apply_layers(maps, first, f, LayerSurface(s.albedo, s.metallic, s.roughness,
        s.occlusion, s.normal, s.geometric, low));
    if (front) {
        o.albedo = l.albedo;
        o.metallic = l.metallic;
        o.roughness = l.roughness;
        o.occlusion = l.occlusion;
        o.normal = l.normal;
    }
    return o;
}

@fragment fn fs_layers(f: VertexOut, @builtin(front_facing) front: bool) -> @location(0) vec4f {
    return lit(f, layered(f, front, surface(f, front), layer_maps, 0u, 0.0));
}

@fragment fn fs_cutout_layers(f: VertexOut, @builtin(front_facing) front: bool)
    -> @location(0) vec4f
{
    let s = surface(f, front);
    if (cut_out(f, s.alpha)) {
        discard;
    }

    return lit(f, layered(f, front, s, layer_maps, 0u, 0.0));
}

@fragment fn fs_blend_layers(f: VertexOut, @builtin(front_facing) front: bool)
    -> @location(0) vec4f
{
    let geometric = normalize(f.normal);
    let b = blend_fragment(f);
    var albedo = vec4f(0.0);
    if (front || kind.alpha_cutout != 0u) {
        albedo = blend_fragment_albedo(b);
    }
    let s = surface_of(f, front, geometric, blend_maps(geometric, b, albedo, front));
    return lit(f, layered(f, front, s, blend_heights, blending.count, blend_low(b)));
}

@fragment fn fs_blend_cutout_layers(f: VertexOut, @builtin(front_facing) front: bool)
    -> @location(0) vec4f
{
    let geometric = normalize(f.normal);
    let b = blend_fragment(f);
    let albedo = blend_fragment_albedo(b);
    if (cut_out(f, f.color.a * albedo.a)) {
        discard;
    }

    let s = surface_of(f, front, geometric, blend_maps(geometric, b, albedo, front));
    return lit(f, layered(f, front, s, blend_heights, blending.count, blend_low(b)));
}
#endif

#include "include/mesh_impostor.wgsl"
