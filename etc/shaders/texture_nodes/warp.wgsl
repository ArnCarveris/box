// The TexWarp node: its coordinates moved by (offset - 0.5) * amount, normalized on the
// sphere

fn box_tex_warp(p: array<vec4u, 4>, i: array<vec4f, 4>, coords: vec4f) -> vec4f {
    let c = i[0];
    let moved = c.xyz + (i[1].xyz - vec3f(0.5)) * i[2].x;
    if (box_texgraph_stage.domain == 1u) {
        let len = length(moved);
        if (len < 1e-6) {
            return c;
        }
        return vec4f(moved / len, c.w);
    }
    return vec4f(moved, c.w);
}
