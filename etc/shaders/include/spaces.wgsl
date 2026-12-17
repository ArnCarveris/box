// Spaces of a portal-room scene as a view sees them (box_portal_shade_pack, src/portal/shading.c):
// a fragment takes the space whose box holds it, a little off its surface along its geometric
// normal, so the inner face of a wall belongs to the room and the outer one to the outdoors, and
// an outdoor surface that faces an open portal of the outdoors close by takes the space behind it
// (space_facing); the terrain is always outdoors (space_outdoors). The space sets the ambient (ambient_space), which lights reach the fragment (space_lights: those of
// its own space directly, those of the spaces behind its open portals and the sun only along rays
// through the openings, space_through and space_sun) and the fog of the air the view ray crosses
// on its way to the eye, split at the portals the space is seen through (space_fog). A view
// without spaces binds a block with a zero header, and every fragment keeps the scene's light.
// The includer declares the View uniform as view (lights.wgsl).
#pragma once
#include "render_origin.wgsl"

// vec4 of the block, BOX_PORTAL_SHADE_MAX.
const SPACE_BLOCK: u32 = 4096u;

// vec4 of the record of a space, BOX_PORTAL_SHADE_RECORD.
const SPACE_RECORD: u32 = 3u;

// vec4 of a light through portals, BOX_PORTAL_SHADE_THROUGH.
const SPACE_THROUGH: u32 = 8u;

// Portals of a fog chain at most, BOX_PORTAL_SHADE_LINKS.
const SPACE_LINKS: u32 = 4u;

// Distance off its surface along the geometric normal of the point whose space a fragment takes.
const SPACE_LOOKUP: f32 = 0.1;

// Distance along its normal within which an outdoor fragment that faces an open portal of the
// outdoors takes the space behind it, BOX_PORTAL_SHADE_FACING.
const SPACE_FACING: f32 = 4.0;

// Least cosine between that normal and the direction into the space: a surface that only grazes
// the opening, such as a cover folded up beside it, stays outdoors whole
// (BOX_PORTAL_SHADE_FACING_COS).
const SPACE_FACING_COS: f32 = 0.7071;

// Distance toward the sun at which it is traced as a point light, BOX_PORTAL_SUN_FAR.
const SPACE_SUN_FAR: f32 = 1000.0;

// Distance outside the planes of an entry a fragment still counts as seen through it.
const SPACE_ENTRY_SLACK: f32 = 0.02;

@group(0) @binding(31) var<uniform> space_block: array<vec4f, 4096>;

// Index of the space of the fragment, 0 for the outdoors, -1 without spaces (space_fragment).
var<private> fragment_space: i32 = -1;

// First vec4 of the record of that space.
var<private> fragment_record: u32 = 0u;

// Bring a world point into the rest of the mover of a box: slot + 1 of the mover, 0 for a box
// that stays, whose three world to rest rows follow the boxes of the block.
fn space_rest(p: vec3f, mover: u32, boxes: u32) -> vec3f {
    if (mover == 0u) {
        return p;
    }

    let rows = 1u + 2u * boxes + 3u * (mover - 1u);
    let q = vec4f(p, 1.0);
    return vec3f(dot(space_block[rows], q), dot(space_block[rows + 1u], q),
        dot(space_block[rows + 2u], q));
}

// A point relative to the render origin of the view in world units, as the block holds its
// boxes and planes (box_portal_shade_pack); the point itself at a render origin of 0.
fn space_world(relative: vec3f) -> vec3f {
    let o = render_origin(view.origin);
    return relative + (vec3f(o.whole) + o.rest);
}

// The space an outdoor point p faces into along n through an open portal of the outdoors within
// SPACE_FACING, 0 for none: the underside of a cover lifting off a hatch is lit as the hold below
// it, not by the sky (box_portal_shade_space). The portals follow the records of the block.
fn space_facing(p: vec3f, n: vec3f) -> i32 {
    let header = space_block[0];
    let at = u32(header.z) + SPACE_RECORD * u32(header.y);
    let room = select(0u, (SPACE_BLOCK - 1u - at) / 3u, at < SPACE_BLOCK);
    let count = min(u32(space_block[min(at, SPACE_BLOCK - 1u)].x), room);
    var result = 0;
    for (var i = 0u; i < count && result == 0; i++) {
        let c = space_block[at + 1u + 3u * i];
        let r = space_block[at + 2u + 3u * i];
        let u = space_block[at + 3u + 3u * i].xyz;
        let toward = normalize(cross(r.xyz, u)) * r.w;
        let d = dot(n, toward);
        let to_center = c.xyz - p;
        let t = select(-1.0, dot(to_center, toward) / d, d > SPACE_FACING_COS);
        let hit = n * t - to_center;
        if (t > 0.0 && t < SPACE_FACING && abs(dot(hit, r.xyz)) <= dot(r.xyz, r.xyz) &&
            abs(dot(hit, u)) <= dot(u, u))
        {
            result = i32(c.w);
        }
    }

    return result;
}

// Find the space of a fragment at world, relative to the render origin, with the geometric
// normal, for the space functions: the space of its owner code when one space owns it (code of
// the space plus one, 1 < owned < 4096), as spaces that share a position never shade each
// other's surfaces; else the space whose box holds it, else the one it faces (space_facing).
fn space_fragment(relative: vec3f, geometric: vec3f, owned: u32) {
    fragment_space = -1;
    let header = space_block[0];
    if (header.w == 0.0) {
        return;
    }

    if (owned > 1u && owned - 1u < u32(header.y)) {
        fragment_space = i32(owned - 1u);
        fragment_record = u32(header.z) + SPACE_RECORD * (owned - 1u);
        return;
    }

    let p = space_world(relative) + geometric * SPACE_LOOKUP;
    let boxes = min(u32(header.x), (SPACE_BLOCK - 1u) / 2u);
    var space = 0;
    var found = false;
    for (var i = 0u; i < boxes; i++) {
        let lo = space_block[1u + 2u * i];
        let hi = space_block[2u + 2u * i];
        let at = space_rest(p, u32(hi.w), boxes);
        if (all(at >= lo.xyz) && all(at <= hi.xyz)) {
            space = i32(lo.w);
            found = true;
            break;
        }
    }

    if (!found) {
        space = space_facing(space_world(relative), geometric);
    }

    fragment_space = space;
    fragment_record = u32(header.z) + SPACE_RECORD * u32(space);
}

// Give a fragment the outdoors wherever it is, for surfaces that are always outdoors: the
// terrain, which runs on under the rooms, so the lamps of a room reach it only through the
// openings of the room.
fn space_outdoors() {
    fragment_space = -1;
    let header = space_block[0];
    if (header.w == 0.0) {
        return;
    }

    fragment_space = 0;
    fragment_record = u32(header.z);
}

// Whether the fragment is in a space with an ambient of its own, which stands in for the sky.
fn space_enclosed() -> bool {
    return fragment_space >= 0 && space_block[fragment_record].x >= 0.0;
}

// Whether the aerial perspective of the atmosphere hazes the fragment: not when it and the eye
// (header w, 1 plus its space) are both in spaces, whose air is not the outdoors'.
fn space_aerial() -> bool {
    return fragment_space <= 0 || space_block[0].w < 1.5;
}

// Ambient light of the fragment in a direction: that of its space, or the scene's ambient for
// the outdoors and without spaces.
fn ambient_space(dir: vec3f, scene: vec3f) -> vec3f {
    if (!space_enclosed()) {
        return scene;
    }

    return space_block[fragment_record].rgb * (0.7 + 0.3 * dir.y);
}

// Whether a point or spot light of the clusters lights the fragment directly: a light outside
// every space or in the space of the fragment. Lights of other spaces reach it through portals.
fn space_lights(light: Light) -> bool {
    return fragment_space < 0 || light.space == 0u || i32(light.space) - 1 == fragment_space;
}

// How much of a light at l reaches p through the opening at a of the block (center, half width,
// half height): the segment from p to l has to cross it. Its edges cast a penumbra as wide as an
// emitter of the size makes it at p.
fn space_aperture(p: vec3f, l: vec3f, a: u32, size: f32) -> f32 {
    let c = space_block[a].xyz;
    let r = space_block[a + 1u].xyz;
    let u = space_block[a + 2u].xyz;
    let n = normalize(cross(r, u));
    let sp = dot(p - c, n);
    let sl = dot(l - c, n);
    if (sp * sl > 0.0 || abs(sp - sl) < 1e-5) {
        return 0.0;
    }

    let h = p + (l - p) * (sp / (sp - sl)) - c;
    let rl = max(length(r), 1e-4);
    let ul = max(length(u), 1e-4);
    let edge = min(rl - abs(dot(h, r)) / rl, ul - abs(dot(h, u)) / ul);
    let w = size * abs(sp) / max(abs(sl), 1e-3) + 0.01;
    return smoothstep(-w, w, edge);
}

// Color of a light at l that reaches p through the openings of the light at rec of the block.
fn space_through_at(rec: u32, p: vec3f, l: vec3f) -> vec3f {
    let t = space_block[rec];
    var vis = space_aperture(p, l, rec + 2u, t.z);
    if (t.y > 1.5) {
        vis *= space_aperture(p, l, rec + 5u, t.z);
    }

    return space_block[rec + 1u].rgb * vis;
}

// Lights that shine into the space of the fragment through its portals, the sun among them.
fn space_through_count() -> u32 {
    if (fragment_space < 0) {
        return 0u;
    }

    return u32(space_block[fragment_record + 2u].w);
}

// First vec4 of the k-th light through portals of the space of the fragment.
fn space_through_record(k: u32) -> u32 {
    return u32(space_block[fragment_record + 2u].z) + k * SPACE_THROUGH;
}

// Index in the light buffer of a light through portals, -1 for the sun.
fn space_through_light(rec: u32) -> i32 {
    return i32(space_block[rec].x);
}

// Color the openings let through of a light through portals at l that reaches p, both relative
// to the render origin.
fn space_through(rec: u32, p: vec3f, l: vec3f) -> vec3f {
    return space_through_at(rec, space_world(p), space_world(l));
}

// Whether the sun shadow counts at the fragment: outside spaces, or in a space the sun lights
// through its openings; space_sun ignores the shadow anywhere else.
fn space_sun_shadowed() -> bool {
    if (fragment_space <= 0) {
        return true;
    }

    let count = space_through_count();
    var result = false;
    for (var k = 0u; k < count; k++) {
        if (space_through_light(space_through_record(k)) < 0) {
            result = true;
        }
    }

    return result;
}

// Factor of a directional light toward l at p, shadowed by shadow: for the fragment of a space,
// the sun through the openings to the outdoors, shadowed, plus the unshadowed sun of the space;
// for the outdoors and without spaces the shadow.
fn space_sun(p: vec3f, l: vec3f, shadow: f32) -> vec3f {
    if (fragment_space <= 0) {
        return vec3f(shadow);
    }

    let wp = space_world(p);
    let lp = wp + l * SPACE_SUN_FAR;
    let count = space_through_count();
    var through = vec3f(0.0);
    for (var k = 0u; k < count; k++) {
        let rec = space_through_record(k);
        if (space_through_light(rec) < 0) {
            through += space_through_at(rec, wp, lp);
        }
    }

    return min(through, vec3f(1.0)) * shadow + vec3f(max(space_block[fragment_record].w, 0.0));
}

// Fog of the air between the eye and world: in scattered light in rgb and transmittance in w.
// The view ray is split at the portals of the entry the fragment is seen through, each stretch
// fogged by the space in front of its portal, the last by the space of the fragment.
fn space_fog(relative: vec3f) -> vec4f {
    let world = space_world(relative);
    if (fragment_space < 0) {
        return vec4f(0.0, 0.0, 0.0, 1.0);
    }

    let own = space_block[fragment_record + 1u];
    let slot = space_block[fragment_record + 2u];
    let eye = space_world(view.camera.xyz);
    let dist = length(world - eye);
    let count = u32(slot.y);
    var at = u32(slot.x);
    var chosen = 0u;
    var found = false;
    for (var e = 0u; e < count && !found; e++) {
        let head = space_block[at];
        let planes = u32(head.x);
        var inside = true;
        for (var k = 0u; k < planes; k++) {
            let pl = space_block[at + 1u + k];
            if (dot(pl.xyz, world) + pl.w < -SPACE_ENTRY_SLACK) {
                inside = false;
                break;
            }
        }

        if (inside || e == 0u) {
            chosen = at;
            found = inside;
        }

        at += 1u + planes + 2u * u32(head.y);
    }

    var links = 0u;
    var chain = 0u;
    if (count > 0u) {
        links = min(u32(space_block[chosen].y), SPACE_LINKS);
        chain = chosen + 1u + u32(space_block[chosen].x);
    }

    var t: array<f32, 5>;
    t[0] = 0.0;
    for (var k = 0u; k < links; k++) {
        let pl = space_block[chain + 2u * k];
        let se = dot(pl.xyz, eye) + pl.w;
        let sp = dot(pl.xyz, world) + pl.w;
        var tk = 1.0;
        if (abs(se - sp) > 1e-6) {
            tk = clamp(se / (se - sp), 0.0, 1.0);
        }
        t[k + 1u] = max(tk, t[k]);
    }

    var e = exp(-dist * (1.0 - t[links]) * own.w);
    var fog = vec4f(own.rgb * (1.0 - e), e);
    for (var k = i32(links) - 1; k >= 0; k--) {
        let f = space_block[chain + 2u * u32(k) + 1u];
        e = exp(-dist * (t[k + 1] - t[k]) * f.w);
        fog = vec4f(fog.rgb * e + f.rgb * (1.0 - e), fog.w * e);
    }

    return fog;
}
