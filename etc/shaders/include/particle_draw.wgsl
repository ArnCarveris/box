#pragma once

struct EmitterBlock {
    @size(608) emitter: Emitter,
};

// Slots of a pool one entry of the chunk buffer holds, BOX_GPU_PARTICLE_CHUNK
const CHUNK: u32 = 64u;

const SQRT2: f32 = 1.4142135623730951;

// Screen width in pixels a card seen edge on keeps, so it shows as a thin line without holes.
const CARD_MIN_PIXELS: f32 = 1.5;

// Share of its size a card at rest is lifted above the ground plane once it lies flat, so it
// does not fight the depth of the ground it lies on.
const CARD_REST_LIFT: f32 = 0.02;

fn particle_drawn_size(emitter: Emitter, index: u32, t: f32) -> f32 {
    let seed = emitter.spawn.y;
    return particle_scaled(particle_draw(seed, index, STREAM_SIZE, emitter.speed_size.zw),
        emitter.curve_rows.x, emitter.curve_max.x, emitter.curve_values.x, t,
        particle_curve_blend(seed, index, CURVE_SIZE, emitter.curve_max.x));
}

// A local emitter draws its particles through its current model
fn particle_drawn_center(emitter: Emitter, p: Particle) -> vec3f {
    if (emitter.gradient_max.w != 0u) {
        return (emitter.model * vec4f(p.position, 1.0)).xyz;
    }

    return p.position;
}

fn particle_drawn_velocity(emitter: Emitter, p: Particle, t: f32) -> vec3f {
    var travel = p.velocity;
    if (emitter.gradient_max.w != 0u) {
        travel = (emitter.model * vec4f(p.velocity, 0.0)).xyz;
    }

    if (emitter.params.z > 0.0 && emitter.gradient_max.y != 0u) {
        travel = particle_moving(travel, particle_motion_scaled(
            particle_motion_velocity(emitter.motion, emitter.spawn.y, p.index, t),
            emitter.turbulence.z));
    }

    return travel;
}
