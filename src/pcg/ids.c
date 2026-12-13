/**
 * @file pcg/ids.c
 * @brief Ids and random values of GPU placement on pairs of 32 bit words, which WGSL computes
 * without 64 bit integers, the same on the CPU as in pcg_place.wgsl.
 */

#include "place.h"

uint32_t box_pcg_mix32(
    uint32_t v)
{
    v ^= v >> 16;
    v *= 0x7feb352du;
    v ^= v >> 15;
    v *= 0x846ca68bu;
    v ^= v >> 16;

    return v;
}

box_pcg_id_t box_pcg_id_hash(
    box_pcg_id_t id,
    uint32_t a,
    uint32_t b)
{
    uint32_t h1 = box_pcg_mix32(id.lo + box_pcg_mix32(id.hi ^ 0x9e3779b9u));
    uint32_t h2 = box_pcg_mix32(h1 ^ box_pcg_mix32(a + 0x85ebca6bu));
    uint32_t lo = box_pcg_mix32(h2 ^ box_pcg_mix32(b + 0xc2b2ae35u));
    uint32_t hi = box_pcg_mix32(lo ^ id.hi ^ box_pcg_mix32(a * 0x27d4eb2fu + b));

    return (box_pcg_id_t){ lo, hi };
}

float box_pcg_id_random(
    box_pcg_id_t id,
    uint32_t salt)
{
    box_pcg_id_t h = box_pcg_id_hash(id, salt, 0x5bd1e995u);

    return (float)(h.lo >> 8) / 16777216.0f;
}

box_pcg_id_t box_pcg_id_cell(
    uint32_t seed,
    int32_t ix,
    int32_t iz,
    uint32_t salt)
{
    return box_pcg_id_hash((box_pcg_id_t){ seed, salt }, (uint32_t)ix, (uint32_t)iz);
}

uint64_t box_pcg_id_value(
    box_pcg_id_t id)
{
    return ((uint64_t)id.hi << 32) | (uint64_t)id.lo;
}
