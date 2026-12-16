fn course_noise(p: vec2f, seed: f32) -> f32 {
    var q = fract(vec3f(p.xyx + seed) * vec3f(0.1031, 0.1030, 0.0973));
    q += dot(q, q.yzx + 33.33);
    return fract((q.x+q.y)*q.z);
}

fn course_color(c: vec3f, fallback: vec3f) -> vec3f {
    return select(c*c, fallback, all(c == vec3f(0.0)));
}

fn course_shade(offset: u32, world: vec3f, normal: vec3f, uv: vec2f, base: vec3f) -> vec3f {
    if (offset == 0u) { return base; }
    let at = offset + u32(cut_data[0].x);
    let h = cut_data[at];
    let kind = u32(h.y);
    if (kind == 0u) { return base; }
    let p = cut_local(at+1u, world);
    let n = abs(cut_local(at+1u, world+normal)-p);
    var plane = select(p.zy, p.xy, n.z > n.x);
    if (n.y > max(n.x,n.z)) { plane = p.xz; }
    let stone = course_color(cut_data[at+4u].rgb,base);
    let infill = course_color(cut_data[at+5u].rgb,base);
    let frame = course_color(cut_data[at+6u].rgb,base*0.45);
    let accent = course_color(cut_data[at+7u].rgb,stone);
    let dims = cut_data[at+8u];
    let joint = cut_data[at+9u];
    let options = cut_data[at+10u];
    let spacing = max(0.02,options.x);
    let grain = course_noise(floor(plane*110.0),h.z)-0.5;
    if (kind == 4u) {
        let grid = vec2f(spacing,max(1.6,2.4 - 0.02*options.z));
        let d = abs(fract(plane/grid+0.5)-0.5)*grid;
        let brace = abs(fract((plane.x+sign(plane.x)*plane.y*options.y)/spacing)-0.5)*spacing;
        let post = min(d.x,d.y) < dims.x*0.5 || (options.y > 0.0 && brace < dims.x*0.34);
        return select(infill, frame, post)*(1.0+grain*0.09);
    }
    if (kind == 5u) {
        let u = plane.x/spacing;
        return select(base*(0.85+0.25*course_noise(vec2f(floor(u),0.0),h.z)),
            frame, fract(u)<0.08)*(1.0+grain*0.14);
    }
    if (kind == 6u) {
        let diamond = fract(vec2f(plane.x+plane.y,plane.x-plane.y)/spacing);
        return select(base,frame,min(diamond.x,diamond.y)<0.075);
    }
    let tiles = kind >= 7u;
    let size = max(vec2f(0.02),select(dims.yx,dims.xy,tiles));
    var q = select(plane,uv,tiles) / size;
    let row = floor(q.y);
    q.x += 0.5*row + dims.z*course_noise(vec2f(row,0.0),h.z);
    if (kind == 2u) { q += 0.08*vec2f(sin(q.y*3.0),cos(q.x*5.0)); }
    let v = course_noise(floor(q),h.z);
    let f = fract(q);
    let d = min(f,1.0-f)*size;
    let edge = min(d.x,d.y);
    if (tiles) {
        let c = select(stone,accent,v < joint.z);
        let relief = select(1.0,1.0-joint.y,edge<joint.x*0.5);
        let shade = mix(select(0.85,joint.w,joint.w>0.0),1.0,f.y);
        return c*relief*shade*(1.0 + (v-0.5)*dims.z + grain*0.07 + dims.w*f.y);
    }
    if (joint.w > 0.0 && v > joint.w) { return infill; }
    let bevel = smoothstep(joint.y*0.5,joint.y*0.5+max(0.002,joint.x),edge);
    let shade = 1.0 - (1.0-bevel)*(joint.z+dims.w);
    return mix(infill*0.65, stone*(0.87+0.26*v), bevel)*shade*(1.0 + grain*0.13);
}
