fn masonry_hash(p: vec2f) -> f32 {
    let q = fract(p * vec2f(.1031,.11369));
    return fract(dot(q, q.yx + 19.19) * (q.x + q.y));
}

fn architectural_noise(p: vec2f) -> f32 {
    let grid = floor(p);
    let f = fract(p);
    let t = f*f*(3.0-2.0*f);
    let a = mix(masonry_hash(grid), masonry_hash(grid+vec2f(1,0)), t.x);
    let b = mix(masonry_hash(grid+vec2f(0,1)), masonry_hash(grid+vec2f(1,1)), t.x);
    return mix(a,b,t.y);
}

fn window_pane(uv: vec2f) -> f32 {
    let p = uv * vec2f(3.6, 2.55);
    let pane = abs(fract(vec2f(p.x + p.y, p.x - p.y)) - .5);
    return smoothstep(.025, .095, min(pane.x, pane.y));
}

fn architectural(world: vec3f, normal: vec3f, uv: vec2f, color: vec3f, kind: u32) -> vec4f {
    var tint = sqrt(color);
    var roughness = .82;
    let wall = select(world.xy,world.zy,abs(normal.x)>abs(normal.z));
    let plane = select(wall,world.xz,abs(normal.y)>.68);
    let grain = architectural_noise(plane*112.) - .5;
    switch kind {
        case 2u: {
            var p = uv * vec2f(2.3,3.3);
            p.x += fract(.5 * floor(p.y)) * .5;
            let cell = fract(p);
            let edge = min(cell, 1.-cell);
            let seam = smoothstep(.018,.057,min(edge.x,edge.y));
            tint *= mix(.55,.84+.28*masonry_hash(floor(p)),seam);
        }
        case 3u, 8u: {
            var p = uv * vec2f(3.75,3.9);
            if kind == 8u { p = uv; }
            p.x += fract(.5 * floor(p.y)) * .5;
            let cell = fract(p);
            let x = min(cell.x,1.0-cell.x);
            let joint = smoothstep(.012,.08,x) * smoothstep(.012,.13,cell.y);
            let variation = .89 + .26 * masonry_hash(floor(p)) + .13 * sin(cell.x * 3.14159);
            roughness = .63;
            tint *= mix(.58,variation,joint);
        }
        case 5u: {
            tint *= .91 + .17 * architectural_noise(world.xz*15.);
        }
        case 6u: {
            tint *= .94 + .10 * architectural_noise(world.xz*3.6+world.y*4.);
        }
        case 7u: {
            let plank = uv.x * 9.;
            let seam = smoothstep(.012,.065,min(fract(plank),1.-fract(plank)));
            let wood = architectural_noise(uv*vec2f(32.,3.));
            tint *= mix(.52,.9+.2*masonry_hash(vec2f(floor(plank),3.))+.1*wood,seam);
        }
        case 9u, 10u: {
            let lead = window_pane(uv);
            tint = mix(vec3f(.2,.19,.2),tint*(.52+.48*smoothstep(0.,1.,uv.y))+
                vec3f(.17,.12,.1),lead);
            roughness = .24;
        }
        default: {}
    }
    tint *= 1. + .038 * grain;
    return vec4f(tint*tint,roughness+.04*grain);
}
