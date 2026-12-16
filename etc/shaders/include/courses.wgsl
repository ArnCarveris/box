fn course_noise(p: vec2f, seed: f32) -> f32 {
    var q = fract(vec3f(p.xyx + seed) * vec3f(0.1031, 0.1030, 0.0973));
    q += dot(q, q.yzx + 33.33);
    return fract((q.x+q.y)*q.z);
}

fn course_color(c: vec3f, fallback: vec3f) -> vec3f {
    return select(c*c, fallback, all(c == vec3f(0.0)));
}

fn course_shade(offset: u32, world: vec3f, normal: vec3f, uv: vec2f, base: vec3f) -> vec3f {
    let face = cross(dpdx(world),dpdy(world));
    if (offset == 0u) { return base; }
    let at = offset + u32(cut_data[0].x);
    let h = cut_data[at];
    let kind = u32(h.y);
    if (kind == 0u) { return base; }
    let p = cut_local(at+1u, world);
    let n = abs(cut_local(at+1u, world+select(normal,normalize(face),dot(face,face)>0.0))-p);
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
        let height = cut_data[at+4u].w;
        let radius = select(cut_data[at+6u].w,cut_data[at+5u].w,n.z>n.x);
        let level = select(2.4,height/max(1.0,options.z),height>0.0);
        let bay = select(spacing,2.0*radius/max(1.0,ceil(2.0*radius/spacing)),radius>0.0);
        let dx = abs(fract((plane.x+radius)/bay+0.5)-0.5)*bay;
        let dy = abs(fract(plane.y/level+0.5)-0.5)*level;
        let braceY = fract(plane.y/level)/max(0.001,options.y);
        let brace = abs(fract((radius-abs(plane.x))/bay-braceY+0.5)-0.5)*bay;
        let border = radius>0.0 && abs(plane.x)>radius-dims.x;
        let post = border || dx < dims.x*0.5 || dy < dims.x*0.5 || (options.y > 0.0 && braceY < 1.0 && brace < dims.x*0.39);
        let wall = select(post, false, height>0.0 && plane.y>height+dims.x*0.5);
        return select(infill, frame, wall)*(1.0+grain*0.09);
    }
    if (kind == 5u) {
        let u = plane.x/spacing;
        return select(base*(0.85+0.25*course_noise(vec2f(floor(u),0.0),h.z)),
            frame, fract(u)<0.08)*(1.0+grain*0.14);
    }
    if (kind == 6u) {
        let diamond = fract(vec2f(plane.x+plane.y,plane.x-plane.y)/spacing);
        return select(base,frame,min(diamond.x,diamond.y)<0.1);
    }
    let tiles = kind >= 7u;
    let size = max(vec2f(0.02),select(dims.yx,dims.xy,tiles));
    var q = select(plane,uv,tiles) / size;
    if (tiles && options.x>0.0) {
        q.y = length(p.xz)/(options.x*size.y);
        let radius = (floor(q.y)+0.5)*options.x*size.y;
        let count = max(4.0, round(6.2831853*radius/size.x));
        q.x = (atan2(p.z,p.x)/6.2831853+0.5)*count;
    }
    if (kind == 2u) { q += 0.08*vec2f(sin(q.y*3.0),cos(q.x*5.0)); }
    let row = floor(q.y);
    q.x += 0.5*row + dims.z*course_noise(vec2f(row,0.0),h.z);
    let jitter = course_noise(vec2f(floor(q.x+0.5),row),h.z+1.0)-0.5;
    q.x += jitter*dims.z*0.52;
    if (tiles) {
        let overlap = dims.z*0.19*(course_noise(floor(q),h.z+3.0)-0.5);
        q.y += overlap;
    }
    let v = course_noise(floor(q),h.z);
    let f = fract(q);
    let d = min(f,1.0-f)*size;
    let edge = min(d.x,d.y);
    if (tiles) {
        let c = select(stone,accent,v < joint.z);
        let gap = joint.x * (0.26+0.16*f.y);
        let bottom = (1.0-f.y)*size.y + (v-0.5)*dims.z*0.045;
        let relief = select(1.0,1.0-joint.y*1.35,min(bottom,d.x)<gap);
        let shade = mix(select(0.85,joint.w,joint.w>0.0),1.0,f.y);
        return c*relief*shade*(1.0 + (v-0.5)*dims.z + grain*0.07 + dims.w*f.y);
    }
    if (joint.w > 0.0 && v > joint.w) { return infill; }
    let bevel = smoothstep(joint.y*0.5,joint.y*0.5+max(0.002,joint.x),edge);
    let light = select(0.5-f.x,f.y-0.5,d.y<d.x);
    let shade = 1.0 + (1.0-bevel)*light*(joint.z+dims.w)*3.8;
    let mortar = smoothstep(0.0,max(0.002,joint.y*0.65),edge);
    return mix(infill*0.69, stone*(0.82+0.36*v), mortar)*shade*(1.0 + grain*0.13);
}
