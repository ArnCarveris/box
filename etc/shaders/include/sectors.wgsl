// Sectors of a portal-room scene as a view sees them (box_portal_shade_pack, src/portal/shading.c):
// a fragment takes the sector whose box holds it, a little off its surface along its geometric
// normal, so the inner face of a wall belongs to the room and the outer one to the outdoors, and
// an outdoor surface that faces an open portal of the outdoors close by takes the sector behind it
// (sector_facing); the terrain is always outdoors (sector_outdoors). The sector sets the ambient
// (ambient_sector), which lights reach the fragment (sector_lights: those of its own sector
// directly, those of the sectors behind its open portals and the sun only along rays through the
// openings, sector_through and sector_sun) and the fog of the air the view ray crosses on its way
// to the eye, split at the portals the sector is seen through (sector_fog). A view without sectors
// binds a block with a zero header, and every fragment keeps the scene's light. The includer
// declares the View uniform as view (lights.wgsl).
#pragma once
#include "render_origin.wgsl"

// vec4 of the block, BOX_PORTAL_SHADE_MAX.
const SECTOR_BLOCK: u32 = 4096u;

// vec4 of the record of a sector, BOX_PORTAL_SHADE_RECORD.
const SECTOR_RECORD: u32 = 4u;

// vec4 of a light through portals, BOX_PORTAL_SHADE_THROUGH.
const SECTOR_THROUGH: u32 = 8u;

// Portals of a fog chain at most, BOX_PORTAL_SHADE_LINKS.
const SECTOR_LINKS: u32 = 4u;

// Distance off its surface along the geometric normal of the point whose sector a fragment takes.
const SECTOR_LOOKUP: f32 = 0.1;

// Openings of the outdoors that one sphere bounds, BOX_PORTAL_SHADE_FACING_GROUP.
const SECTOR_FACING_GROUP: u32 = 8u;

// Distance along its normal within which an outdoor fragment that faces an open portal of the
// outdoors takes the sector behind it, BOX_PORTAL_SHADE_FACING.
const SECTOR_FACING: f32 = 4.0;

// Least cosine between that normal and the direction into the sector: a surface that only grazes
// the opening, such as a cover folded up beside it, stays outdoors whole
// (BOX_PORTAL_SHADE_FACING_COS).
const SECTOR_FACING_COS: f32 = 0.7071;

// Distance toward the sun at which it is traced as a point light, BOX_PORTAL_SUN_FAR.
const SECTOR_SUN_FAR: f32 = 1000.0;

// Bit of the owner code of a draw of a body that passes doorways, BOX_SECTOR_OWNER_ACTOR.
const SECTOR_OWNER_ACTOR: u32 = 0x40000000u;

// How far past the plane of an opening a light still shines back through it, BOX_PORTAL_LIGHT_EDGE.
const SECTOR_APERTURE_EDGE = 0.01;

// Distance outside the planes of an entry a fragment still counts as seen through it.
const SECTOR_ENTRY_SLACK: f32 = 0.02;

@group(0) @binding(31) var<uniform> sector_block: array<vec4f, 4096>;

// Index of the sector of the fragment, 0 for the outdoors, -1 without sectors (sector_fragment).
var<private> fragment_sector: i32 = -1;

// First vec4 of the record of that sector.
var<private> fragment_record: u32 = 0u;

// Bring a world point into the rest of the mover of a box: slot + 1 of the mover, 0 for a box
// that stays, whose three world to rest rows follow the boxes of the block.
fn sector_rest(p: vec3f, mover: u32, boxes: u32) -> vec3f {
    if (mover == 0u) {
        return p;
    }

    let rows = 1u + 2u * boxes + 3u * (mover - 1u);
    let q = vec4f(p, 1.0);
    return vec3f(dot(sector_block[rows], q), dot(sector_block[rows + 1u], q),
        dot(sector_block[rows + 2u], q));
}

// A point relative to the render origin of the view in world units, as the block holds its
// boxes and planes (box_portal_shade_pack); the point itself at a render origin of 0.
fn sector_world(relative: vec3f) -> vec3f {
    let o = render_origin(view.origin);
    return relative + (vec3f(o.whole) + o.rest);
}

// The sector an outdoor point p faces into along n through an open portal of the outdoors within
// SECTOR_FACING, 0 for none: the underside of a cover lifting off a hatch is lit as the hold below
// it, not by the sky (box_portal_shade_sector). The portals follow the records of the block, each
// with the square of the distance to its center past which nothing faces it, as the sphere of each
// SECTOR_FACING_GROUP of them, which follow the portals.
fn sector_facing(p: vec3f, n: vec3f) -> i32 {
    let header = sector_block[0];
    let at = u32(header.z) + SECTOR_RECORD * u32(header.y);
    let room = select(0u, (SECTOR_BLOCK - 1u - at) * 8u / 25u, at < SECTOR_BLOCK);
    let count = min(u32(sector_block[min(at, SECTOR_BLOCK - 1u)].x), room);
    var result = 0;
    for (var i = 0u; i < count && result == 0; i++) {
        if (i % SECTOR_FACING_GROUP == 0u) {
            let group = sector_block[at + 1u + 3u * count + i / SECTOR_FACING_GROUP];
            let away = group.xyz - p;
            if (dot(away, away) > group.w) {
                i += SECTOR_FACING_GROUP - 1u;
                continue;
            }
        }

        let c = sector_block[at + 1u + 3u * i];
        let up = sector_block[at + 3u + 3u * i];
        let to_center = c.xyz - p;
        if (dot(to_center, to_center) > up.w) {
            continue;
        }

        let r = sector_block[at + 2u + 3u * i];
        let u = up.xyz;
        let toward = normalize(cross(r.xyz, u)) * r.w;
        let d = dot(n, toward);
        let t = select(-1.0, dot(to_center, toward) / d, d > SECTOR_FACING_COS);
        let hit = n * t - to_center;
        if (t > 0.0 && t < SECTOR_FACING && abs(dot(hit, r.xyz)) <= dot(r.xyz, r.xyz) &&
            abs(dot(hit, u)) <= dot(u, u))
        {
            result = i32(c.w);
        }
    }

    return result;
}

// Find the sector of a fragment at world, relative to the render origin, with the geometric
// normal, for the sector functions: the sector of its owner code when one sector owns it (code of
// the sector plus one, 1 < owned < 4096), as sectors that share a position never shade each
// other's surfaces; else the sector whose box holds it, else the one it faces (sector_facing).
fn sector_fragment(relative: vec3f, geometric: vec3f, owned: u32) {
    fragment_sector = -1;
    let header = sector_block[0];
    if (header.w == 0.0) {
        return;
    }

    if (owned > 1u && owned - 1u < u32(header.y)) {
        fragment_sector = i32(owned - 1u);
        fragment_record = u32(header.z) + SECTOR_RECORD * (owned - 1u);
        return;
    }

    let p = sector_world(relative) + geometric * SECTOR_LOOKUP;
    let boxes = min(u32(header.x), (SECTOR_BLOCK - 1u) / 2u);
    var sector = 0;
    var found = false;
    for (var i = 0u; i < boxes; i++) {
        let lo = sector_block[1u + 2u * i];
        let hi = sector_block[2u + 2u * i];
        let at = sector_rest(p, u32(hi.w), boxes);
        if (all(at >= lo.xyz) && all(at <= hi.xyz)) {
            sector = i32(lo.w);
            found = true;
            break;
        }
    }

    if (!found) {
        sector = sector_facing(sector_world(relative), geometric);
    }

    fragment_sector = sector;
    fragment_record = u32(header.z) + SECTOR_RECORD * u32(sector);
}

// The same for a fragment of a mesh, whose code has bit 12 set for a body that passes doorways
// (vertex_owner_out).
fn sector_fragment_owned(relative: vec3f, geometric: vec3f, code: u32) {
    sector_fragment(relative, geometric, code & 0xFFFu);
    if (code > 0xFFFu && fragment_sector > 0) {
        fragment_sector = sector_straddled(sector_world(relative), fragment_sector);
        fragment_record = u32(sector_block[0].z) + SECTOR_RECORD * u32(fragment_sector);
    }
}

// The sector a point p of a body that owner owns is in while the body is in a doorway, so that its
// light does not change at once when its owner does: owner while that holds it, else the sector of
// the same place that does, or the outdoors past an opening of owner to them.
fn sector_straddled(p: vec3f, owner: i32) -> i32 {
    let header = sector_block[0];
    let boxes = min(u32(header.x), (SECTOR_BLOCK - 1u) / 2u);
    let records = u32(header.z);
    let place = sector_block[records + SECTOR_RECORD * u32(owner) + 3u].w;
    var other = -1;
    for (var i = 0u; i < boxes; i++) {
        let lo = sector_block[1u + 2u * i];
        let hi = sector_block[2u + 2u * i];
        let at = sector_rest(p, u32(hi.w), boxes);
        if (all(at >= lo.xyz) && all(at <= hi.xyz)) {
            let sector = i32(lo.w);
            if (sector == owner) {
                return owner;
            }

            if (other < 0 && sector_block[records + SECTOR_RECORD * u32(sector) + 3u].w == place) {
                other = sector;
            }
        }
    }

    if (other >= 0) {
        return other;
    }

    let first = records + SECTOR_RECORD * u32(header.y);
    let room = select(0u, (SECTOR_BLOCK - 1u - first) * 8u / 25u, first < SECTOR_BLOCK);
    let count = min(u32(sector_block[min(first, SECTOR_BLOCK - 1u)].x), room);
    for (var i = 0u; i < count; i++) {
        let c = sector_block[first + 1u + 3u * i];
        if (i32(c.w) != owner) {
            continue;
        }

        let r = sector_block[first + 2u + 3u * i];
        let u = sector_block[first + 3u + 3u * i].xyz;
        let d = p - c.xyz;
        if (dot(d, cross(r.xyz, u)) * r.w < 0.0 && abs(dot(d, r.xyz)) <= dot(r.xyz, r.xyz) &&
            abs(dot(d, u)) <= dot(u, u))
        {
            return 0;
        }
    }

    return owner;
}

// Give a fragment the outdoors wherever it is, for surfaces that are always outdoors: the
// terrain, which runs on under the rooms, so the lamps of a room reach it only through the
// openings of the room.
fn sector_outdoors() {
    fragment_sector = -1;
    let header = sector_block[0];
    if (header.w == 0.0) {
        return;
    }

    fragment_sector = 0;
    fragment_record = u32(header.z);
}

// Whether the image of a reflection probe shows the sector of the fragment. Of the sectors that
// share a position only one is in the place of the outdoors (box_portal_place): the probes that show
// that place, code 0, light its sectors, any other only its own sector, code its index plus one.
fn sector_shown(code: f32) -> bool {
    if (fragment_sector < 0) {
        return true;
    }

    if (code == 0.0) {
        return sector_block[fragment_record + 3u].w == 0.0;
    }

    return i32(code) - 1 == fragment_sector;
}

// Whether the fragment is in a sector with an ambient of its own, which stands in for the sky.
fn sector_enclosed() -> bool {
    return fragment_sector >= 0 && sector_block[fragment_record].x >= 0.0;
}

// Whether the aerial perspective of the atmosphere hazes the fragment: not when it and the eye
// (header w, 1 plus its sector) are both in sectors, whose air is not the outdoors'.
fn sector_aerial() -> bool {
    return fragment_sector <= 0 || sector_block[0].w < 1.5;
}

// Ambient light of the fragment in a direction: that of its sector, or the scene's ambient for
// the outdoors and without sectors.
fn ambient_sector(dir: vec3f, scene: vec3f) -> vec3f {
    if (!sector_enclosed()) {
        return scene;
    }

    return mix(sector_block[fragment_record + 3u].rgb, sector_block[fragment_record].rgb,
        dir.y * 0.5 + 0.5);
}

// Whether a point or spot light of the clusters lights the fragment directly: a light outside
// every sector or in the sector of the fragment. Lights of other sectors reach it through portals.
fn sector_lights(light: Light) -> bool {
    return fragment_sector < 0 || light.sector == 0u || i32(light.sector) - 1 == fragment_sector;
}

// How much of a light at l reaches p through the opening at a of the block (center, half width,
// half height): the segment from p to l has to cross it. Its edges cast a penumbra as wide as an
// emitter of the size makes it at p, but no wider than the opening: a light that passes through it
// lights the other side in full, as it does past it.
fn sector_aperture(p: vec3f, l: vec3f, a: u32, size: f32) -> f32 {
    let c = sector_block[a].xyz;
    let r = sector_block[a + 1u].xyz;
    let u = sector_block[a + 2u].xyz;
    let n = normalize(cross(r, u));
    let sp = dot(p - c, n);
    let past = dot(l - c, n) * sign(sp);
    if (past > SECTOR_APERTURE_EDGE) {
        return 0.0;
    }

    let sl = max(-past, 1e-3);
    let h = p + (l - p) * (abs(sp) / (abs(sp) + sl)) - c;
    let rl = max(length(r), 1e-4);
    let ul = max(length(u), 1e-4);
    let edge = min(rl - abs(dot(h, r)) / rl, ul - abs(dot(h, u)) / ul);
    let w = min(size * abs(sp) / sl + 0.01, min(rl, ul));
    return smoothstep(-w, w, edge);
}

// Color of a light at l that reaches p through the openings of the light at rec of the block.
fn sector_through_at(rec: u32, p: vec3f, l: vec3f) -> vec3f {
    let t = sector_block[rec];
    var vis = sector_aperture(p, l, rec + 2u, t.z);
    if (t.y > 1.5) {
        vis *= sector_aperture(p, l, rec + 5u, t.z);
    }

    return sector_block[rec + 1u].rgb * vis;
}

// Lights that shine into the sector of the fragment through its portals, the sun among them.
fn sector_through_count() -> u32 {
    if (fragment_sector < 0) {
        return 0u;
    }

    return u32(sector_block[fragment_record + 2u].w);
}

// First vec4 of the k-th light through portals of the sector of the fragment.
fn sector_through_record(k: u32) -> u32 {
    return u32(sector_block[fragment_record + 2u].z) + k * SECTOR_THROUGH;
}

// Index in the light buffer of a light through portals, -1 for the sun.
fn sector_through_light(rec: u32) -> i32 {
    return i32(sector_block[rec].x);
}

// Color the openings let through of a light through portals at l that reaches p, both relative
// to the render origin.
fn sector_through(rec: u32, p: vec3f, l: vec3f) -> vec3f {
    return sector_through_at(rec, sector_world(p), sector_world(l));
}

// Whether the sun shadow counts at the fragment: outside sectors, in a sector the sun lights
// through its openings, or in an apart sector with a sun of its own (a sun below 0 in its record);
// sector_sun ignores the shadow anywhere else.
fn sector_sun_shadowed() -> bool {
    if (fragment_sector <= 0) {
        return true;
    }

    let count = sector_through_count();
    var result = sector_block[fragment_record].w < 0.0;
    for (var k = 0u; k < count; k++) {
        if (sector_through_light(sector_through_record(k)) < 0) {
            result = true;
        }
    }

    return result;
}

// Factor of a directional light toward l at p, shadowed by shadow: for the fragment of a sector,
// the sun through the openings to the outdoors, shadowed, plus the sun of the sector, shadowed when
// it is its own; for the outdoors and without sectors the shadow.
fn sector_sun(p: vec3f, l: vec3f, shadow: f32) -> vec3f {
    if (fragment_sector <= 0) {
        return vec3f(shadow);
    }

    let wp = sector_world(p);
    let lp = wp + l * SECTOR_SUN_FAR;
    let count = sector_through_count();
    var through = vec3f(0.0);
    for (var k = 0u; k < count; k++) {
        let rec = sector_through_record(k);
        if (sector_through_light(rec) < 0) {
            through += sector_through_at(rec, wp, lp);
        }
    }

    let sun = sector_block[fragment_record].w;
    let own = select(sun, -sun * shadow, sun < 0.0);
    return min(through, vec3f(1.0)) * shadow + vec3f(own);
}

// First vec4 of the entry of the sector of the fragment that world is seen through, else of its
// first unless it has to be seen, 0 for none.
fn sector_entry_of(world: vec3f, seen: bool) -> u32 {
    let slot = sector_block[fragment_record + 2u];
    let count = u32(slot.y);
    var at = u32(slot.x);
    var chosen = 0u;
    var found = false;
    for (var e = 0u; e < count && !found; e++) {
        let head = sector_block[at];
        let planes = u32(head.x);
        var inside = true;
        for (var k = 0u; k < planes; k++) {
            let pl = sector_block[at + 1u + k];
            if (dot(pl.xyz, world) + pl.w < -SECTOR_ENTRY_SLACK) {
                inside = false;
                break;
            }
        }

        if (inside || (e == 0u && !seen)) {
            chosen = at;
            found = inside;
        }

        at += 1u + planes + 2u * u32(head.y);
    }

    return chosen;
}

// Share of the way from the eye to world at the plane pl of a portal, 1 for one not crossed.
fn sector_crossing(eye: vec3f, world: vec3f, pl: vec4f) -> f32 {
    let se = dot(pl.xyz, eye) + pl.w;
    let sp = dot(pl.xyz, world) + pl.w;
    return select(1.0, clamp(se / (se - sp), 0.0, 1.0), se * sp < 0.0);
}

// Share of the way from the eye to a point of the sector of the fragment at which the view ray
// enters that sector, through the last portal of its entry: 0 in the sector of the eye.
fn sector_entered(relative: vec3f) -> f32 {
    let chosen = sector_entry_of(sector_world(relative), false);
    if (fragment_sector < 0 || chosen == 0u) {
        return 0.0;
    }

    let head = sector_block[chosen];
    let links = min(u32(head.y), SECTOR_LINKS);
    if (links == 0u) {
        return 0.0;
    }

    return sector_crossing(sector_world(view.camera.xyz), sector_world(relative),
        sector_block[chosen + 1u + u32(head.x) + 2u * (links - 1u)]);
}

// Whether a point of the sector of the fragment is seen past a portal of the sector of the eye.
fn sector_beyond(relative: vec3f) -> bool {
    return sector_entry_of(sector_world(relative), true) != 0u && sector_entered(relative) < 1.0;
}

// A point in the rest of the mover that carries the sector of the eye, such as a ship: a pattern
// there stays with the sector.
fn sector_carried(relative: vec3f) -> vec3f {
    let header = sector_block[0];
    let boxes = min(u32(header.x), (SECTOR_BLOCK - 1u) / 2u);
    var mover = 0u;
    for (var i = 0u; i < boxes; i++) {
        if (sector_block[1u + 2u * i].w == header.w - 1.0) {
            mover = u32(sector_block[2u + 2u * i].w);
            break;
        }
    }

    return sector_rest(sector_world(relative), mover, boxes);
}

// Fog of the air between the eye and world: in scattered light in rgb and transmittance in w.
// The view ray is split at the portals of the entry the fragment is seen through, each stretch
// fogged by the sector in front of its portal, the last by the sector of the fragment.
fn sector_fog(relative: vec3f) -> vec4f {
    return sector_fog_before(relative, sector_block[fragment_record + 1u]);
}

// The same with own as the fog of the last stretch.
fn sector_fog_before(relative: vec3f, own: vec4f) -> vec4f {
    let world = sector_world(relative);
    if (fragment_sector < 0) {
        return vec4f(0.0, 0.0, 0.0, 1.0);
    }

    let eye = sector_world(view.camera.xyz);
    let dist = length(world - eye);
    let chosen = sector_entry_of(world, false);
    var links = 0u;
    var chain = 0u;
    if (chosen > 0u) {
        links = min(u32(sector_block[chosen].y), SECTOR_LINKS);
        chain = chosen + 1u + u32(sector_block[chosen].x);
    }

    var t: array<f32, 5>;
    t[0] = 0.0;
    for (var k = 0u; k < links; k++) {
        let pl = sector_block[chain + 2u * k];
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
        let f = sector_block[chain + 2u * u32(k) + 1u];
        e = exp(-dist * (t[k + 1] - t[k]) * f.w);
        fog = vec4f(fog.rgb * e + f.rgb * (1.0 - e), fog.w * e);
    }

    return fog;
}
