fn cut_world(p: vec3f, packed: vec4i) -> vec3f {
    let origin = render_origin(packed);
    return p + origin.rest + vec3f(origin.whole);
}

fn cut_local(i: u32, world: vec3f) -> vec3f {
    let p = vec4f(world, 1.0);
    return vec3f(dot(cut_data[i], p), dot(cut_data[i+1u], p), dot(cut_data[i+2u], p));
}

fn cut_texel(layer: u32, x: u32, y: u32) -> f32 {
    return cut_data[layer + y*16u + x/4u][x%4u];
}

fn cut_inside(i: u32, world: vec3f) -> bool {
    let lo = cut_data[i+3u];
    let hi = cut_data[i+4u];
    let kind = u32(lo.w);
    let s = cut_data[i+5u];
    let center = cut_data[i+6u];
    let extra = cut_data[i+7u];
    var p = cut_local(i, world) - center.xyz;
    if (hi.w > 0.0) {
        let axis = u32(hi.w)-1u;
        if (extra.x > 0.0 && abs(p[axis]) > extra.x * 0.5) { return false; }
        p[axis] = 0.0;
    }
    if (any(abs(p) > s.xyz)) { return false; }
    let a = p / max(s.xyz, vec3f(0.000001));
    if (kind == 1u || kind == 2u) {
        let h = (p.y - s.y + s.w) / max(s.w, 0.000001);
        if (h <= 0.0) { return true; }
        let x = abs(a.x);
        if (kind == 1u) { return h*h + x*x <= 1.0; }
        return 3.0*h*h + (1.0+x)*(1.0+x) <= 4.0;
    }
    if (kind == 3u) { return dot(a.xz, a.xz) <= 1.0; }
    if (kind == 4u) { return dot(a, a) <= 1.0; }
    if (kind == 5u) { return length(a.xz) <= (1.0-a.y)*0.5; }
    if (kind == 6u) { return (1.0+a.y)*s.w <= 2.0*ceil((1.0-a.z)*0.5*s.w); }
    if (kind == 9u) {
        let axis = u32(hi.w)-1u;
        let uv = vec2u((axis+1u)%3u, (axis+2u)%3u);
        let radius = max(vec2f(0.000001), vec2f(s[uv.x], s[uv.y])-extra.y);
        let xy = clamp(vec2f(31.5)+vec2f(p[uv.x],p[uv.y])*32.0/radius,vec2f(0.0),vec2f(63.0));
        let cell = min(vec2u(62u),vec2u(xy));
        let f = xy-vec2f(cell);
        let layer = u32(cut_data[0].x)+u32(extra.z);
        let x = cell.x;
        let y = cell.y;
        let d0 = mix(cut_texel(layer,x,y),cut_texel(layer,x+1u,y),f.x);
        let d1 = mix(cut_texel(layer,x,y+1u),cut_texel(layer,x+1u,y+1u),f.x);
        return mix(d0,d1,f.y) <= extra.y;
    }
    if (kind == 10u) {
        let radial = max(0.0,length(p.xz)-s.w);
        return radial*radial + p.y*p.y <= s.y*s.y;
    }
    if (kind == 7u || kind == 8u) {
        let q = p + center.xyz;
        var inside = false;
        var d = 1e10;
        if (kind == 8u) {
            d = (1.0 - length(a.xz)) * min(s.x, s.z);
            inside = d >= 0.0;
        } else {
            for (var j = 0u; j < u32(extra.w); j++) {
                let edge = cut_data[i+8u+j];
                let u = edge.zw-edge.xy;
                let b = q.xz-edge.xy;
                if ((edge.y > q.z) != (edge.w > q.z) && b.x < u.x*b.y/u.y) {
                    inside = !inside;
                }
                if (extra.z != 1.0 || abs(u.x) >= abs(u.y)) {
                    d = min(d, length(b-u*clamp(dot(b,u)/max(dot(u,u),0.000001),0.0,1.0)));
                }
            }
        }
        return (inside || (kind == 7u && d <= extra.y)) && q.y <= s.w + center.w*d + extra.y;
    }
    return true;
}

fn cut_discard(offset: u32, world: vec3f) -> bool {
    if (offset == 0u) { return false; }
    let at = offset + u32(cut_data[0].x);
    let h = cut_data[at];
    if (h.w > 0.0) { return true; }
    let count = u32(h.x);
    if (count == 0u) { return false; }
    let bounds = u32(cut_data[0].x) + u32(cut_data[at + 7u].w);
    let bins = bounds + 2u * count;
    var cell = vec3u(0u);
    if (count >= 5u) {
        let q = (world - cut_data[bins].xyz) * cut_data[bins + 1u].xyz;
        cell = vec3u(clamp(q, vec3f(0.0), vec3f(15.0)));
    }
    for (var start = 0u; start < count; start += 24u) {
        var mask: u32;
        if (count >= 5u) {
            let row = bins + 2u + (start / 24u) * 16u;
            mask = u32(cut_data[row + cell.x].x) & u32(cut_data[row + cell.y].y)
                & u32(cut_data[row + cell.z].z);
        } else {
            mask = (1u << count) - 1u;
        }
        while (mask != 0u) {
            let i = bounds + 2u * (start + firstTrailingBit(mask));
            let lo = cut_data[i];
            let hi = cut_data[i + 1u];
            if (all(world >= lo.xyz) && all(world <= hi.xyz)) {
                if (cut_inside(u32(cut_data[0].x) + u32(lo.w), world)) { return true; }
            }
            mask &= mask - 1u;
        }
    }
    return false;
}
