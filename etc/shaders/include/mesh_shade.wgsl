// The metallic roughness surface of the fragments of mesh.wgsl and terrain.wgsl and its light: a
// GGX specular and a Lambert diffuse lobe. The includer includes mesh_common.wgsl,
// mesh_indirect.wgsl and mesh_direct.wgsl first and defines surface_indirect, the indirect light
// of a fragment (indirect_light or a variant of it).
#pragma once

// The occlusion scales the indirect light only. geometric is the vertex normal before the normal
// map, which the shadow lookup is offset along, and shade the share of the first directional
// light the heights of a terrain hold back (0 for none).
struct Surface {
    albedo: vec3f,
    alpha: f32,
    metallic: f32,
    roughness: f32,
    occlusion: f32,
    emissive: vec3f,
    normal: vec3f,
    geometric: vec3f,
    shade: f32,
};

// Light reflected toward the eye by one light arriving from direction l with a radiance, faded by
// the shadow terminator of the shading normal (shadow_terminator).
fn light_lobes(s: Surface, v: vec3f, l: vec3f, radiance: vec3f, side: u32) -> Lit {
    let n = s.normal;
    let a = s.roughness * s.roughness;
    let f0 = mix(vec3f(0.04), s.albedo, s.metallic);
    let diffuse_color = s.albedo * (1.0 - s.metallic);
    let ndv = max(dot(n, v), 1e-4);
    let h = normalize(l + v);
    let ndl = max(dot(n, l), 0.0);
    let ndh = max(dot(n, h), 0.0);
    let ldh = max(dot(l, h), 0.0);
    let f = fresnel_schlick(ldh, f0);
    let specular = distribution_ggx(ndh, a) * visibility_smith(ndv, ndl, a) * f;
    let diffuse = (vec3f(1.0) - f) * diffuse_color / PI;
    let shaded = ndl * shadow_terminator(s.geometric, n, l);
    return Lit(diffuse * radiance * shaded, specular * radiance * shaded);
}

// An unlit view shows the albedo as the diffuse part and the emission as the specular one, a
// view of an impostor frame its channel (impostor_channel). The split sum scale and bias already
// integrate the Fresnel over the GGX lobe of the roughness, so the grazing reflection of a rough
// surface fades without a roughness aware f90. What the lobe reflects is not available to the
// diffuse term, as 1 - F in light_lobes().
fn shade(s: Surface, v: vec3f, world: vec3f) -> Lit {
#ifdef BOX_IMPOSTOR_BAKE
    if (view.lights.z > 1u) {
        return impostor_channel(s.albedo, s.normal, world);
    }
#endif

    if (view.lights.z == 0u) {
        return Lit(s.albedo, s.emissive);
    }

    let n = s.normal;
    let a = s.roughness * s.roughness;
    let f0 = mix(vec3f(0.04), s.albedo, s.metallic);
    let diffuse_color = s.albedo * (1.0 - s.metallic);
    let ndv = max(dot(n, v), 1e-4);
    let ab = env_brdf(s.roughness, ndv);
    let spec = mix(reflect(-v, n), n, a);
    let cluster = fragment_cluster(world);
    let e = surface_indirect(world, n, spec, s.roughness, cluster);
    let specular_albedo = f0 * ab.x + ab.y;
    let indirect_specular = specular_albedo * e.specular *
        specular_occlusion(ndv, s.occlusion, a);
    let indirect_diffuse = (vec3f(1.0) - specular_albedo) * diffuse_color * e.diffuse *
        s.occlusion;
    let direct = lights_direct(s, v, world, cluster, 1u, 0.0);
    return Lit(direct.diffuse + indirect_diffuse, direct.specular + indirect_specular +
        s.emissive);
}
