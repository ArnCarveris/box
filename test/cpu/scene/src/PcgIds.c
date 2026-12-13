/**
 * @file PcgIds.c
 * @brief Tests for the ids of GPU placement on pairs of 32 bit words (src/pcg/ids.c) against
 * fixed vectors, which the Placement.ids test of test/gpu/render checks pcg_place.wgsl against.
 */

#include <box.h>
#include <bake_test.h>
#include "place.h"

void PcgIds_mix(void) {
    test_uint(box_pcg_mix32(0), 0);
    test_uint(box_pcg_mix32(1), 0x688990c0u);
    test_uint(box_pcg_mix32(0x9e3779b9u), 0x1fce552u);
}

void PcgIds_hash(void) {
    box_pcg_id_t h = box_pcg_id_hash((box_pcg_id_t){0, 0}, 0, 0);
    test_uint(h.lo, 0x881ce93u);
    test_uint(h.hi, 0x43d5e2e2u);
    h = box_pcg_id_hash((box_pcg_id_t){1, 2}, 3, 4);
    test_uint(h.lo, 0x30e753e8u);
    test_uint(h.hi, 0xda5c87e5u);
    h = box_pcg_id_hash((box_pcg_id_t){0xdeadbeefu, 0x12345678u}, 7, 0xffffffffu);
    test_uint(h.lo, 0x3783962au);
    test_uint(h.hi, 0xd4e73bb5u);
    h = box_pcg_id_hash((box_pcg_id_t){5, 0}, (uint32_t)-3, (uint32_t)-9);
    test_uint(h.lo, 0xe78c5719u);
    test_uint(h.hi, 0x2d4e2f2cu);
}

void PcgIds_random(void) {
    test_flt(box_pcg_id_random((box_pcg_id_t){1, 2}, 10), 5422284.0f / 16777216.0f);
    test_flt(box_pcg_id_random((box_pcg_id_t){0xdeadbeefu, 0x12345678u}, 6),
        4046572.0f / 16777216.0f);
}

void PcgIds_cell(void) {
    box_pcg_id_t h = box_pcg_id_cell(42, -7, 11, 15);
    test_uint(h.lo, 0xa9d7e3f3u);
    test_uint(h.hi, 0xa22f21c0u);
}

void PcgIds_value(void) {
    test_uint(box_pcg_id_value((box_pcg_id_t){0x89abcdefu, 0x01234567u}),
        0x0123456789abcdefull);
}
