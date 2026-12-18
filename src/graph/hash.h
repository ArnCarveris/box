#ifndef BOX_GRAPH_HASH_H
#define BOX_GRAPH_HASH_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>

static inline uint64_t box_graph_rotate(uint64_t x, unsigned count)
{
    return (x << count) | (x >> (64 - count));
}

static inline uint64_t box_graph_hash_round(uint64_t state, uint64_t word)
{
    return box_graph_rotate(state + word * 14029467366897019727ull, 31) *
        11400714785074694791ull;
}

static inline uint64_t box_graph_hash(uint64_t seed, const void *data, size_t size)
{
    const uint64_t p1 = 11400714785074694791ull, p2 = 14029467366897019727ull;
    const uint64_t p3 = 1609587929392839161ull, p4 = 9650029242287828579ull;
    const uint64_t p5 = 2870177450012600261ull;
    const uint8_t *bytes = data;
    uint64_t hash = seed + p5;
    size_t left = size;
    if (left >= 32) {
        uint64_t lanes[4] = {seed + p1 + p2, seed + p2, seed, seed - p1};
        do {
            uint64_t words[4];
            memcpy(words, bytes, sizeof(words));
            for (int i = 0; i < 4; i ++) {
                lanes[i] = box_graph_hash_round(lanes[i], words[i]);
            }
            bytes += 32;
            left -= 32;
        } while (left >= 32);
        hash = box_graph_rotate(lanes[0], 1) + box_graph_rotate(lanes[1], 7) +
            box_graph_rotate(lanes[2], 12) + box_graph_rotate(lanes[3], 18);
        for (int i = 0; i < 4; i ++) {
            hash = (hash ^ box_graph_hash_round(0, lanes[i])) * p1 + p4;
        }
    }
    hash += size;
    while (left >= 8) {
        uint64_t word;
        memcpy(&word, bytes, sizeof(word));
        hash = box_graph_rotate(hash ^ box_graph_hash_round(0, word), 27) * p1 + p4;
        bytes += 8;
        left -= 8;
    }
    if (left >= 4) {
        uint32_t word;
        memcpy(&word, bytes, sizeof(word));
        hash = box_graph_rotate(hash ^ word * p1, 23) * p2 + p3;
        bytes += 4;
        left -= 4;
    }
    for (size_t i = 0; i < left; i ++) {
        hash = box_graph_rotate(hash ^ bytes[i] * p5, 11) * p1;
    }
    hash = (hash ^ (hash >> 33)) * p2;
    hash = (hash ^ (hash >> 29)) * p3;
    return hash ^ (hash >> 32);
}

#endif
