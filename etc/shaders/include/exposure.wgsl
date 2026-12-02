// The adapted exposure the auto exposure pass writes and the tonemap reads.
#pragma once

// ev is the exposure in stops, scale 2^ev, average the measured average log luminance; ready is
// 1 once the exposure was adapted, the buffer starts out zeroed.
struct Exposure {
    ev: f32,
    scale: f32,
    average: f32,
    ready: f32,
};
