/**
 * @file types/hash.c
 * @brief Compute XXH64 over unaligned byte sequences.
 */

#include "hash.h"
#include <string.h>

/** Rotate a 64-bit word to the left.
 *
 * @param n Word to rotate
 * @param bits Number of bits to rotate
 * @return Rotated word
 */
static inline uint64_t box_rotl64(
    uint64_t n,
    int bits)
{
    return (n << bits) | (n >> (64 - bits));
}

/** Mix one word into a lane of the XXH64 accumulator.
 *
 * @param acc Current accumulator
 * @param word Next input word
 * @return Updated lane
 */
static inline uint64_t box_xxh64_round(
    uint64_t acc,
    uint64_t word)
{
    return box_rotl64(acc + word * 0xc2b2ae3d27d4eb4full, 31) * 0x9e3779b185ebca87ull;
}

uint64_t box_xxh64(
    uint64_t seed,
    const void *data,
    size_t size)
{
    const uint64_t p1 = 0x9e3779b185ebca87ull, p2 = 0xc2b2ae3d27d4eb4full;
    const uint64_t p3 = 0x165667b19e3779f9ull, p4 = 0x85ebca77c2b2ae63ull;
    const uint64_t p5 = 0x27d4eb2f165667c5ull;
    const uint8_t *bytes = data;
    uint64_t h = seed + p5;
    size_t left = size;
    if (left >= 32) {
        uint64_t a[4] = { seed + p1 + p2, seed + p2, seed, seed - p1 };
        do {
            uint64_t words[4];
            memcpy(words, bytes, sizeof(words));
            for (int i = 0; i < 4; i ++) {
                a[i] = box_xxh64_round(a[i], words[i]);
            }

            left -= sizeof(words);
            bytes += sizeof(words);
        } while (left >= 32);
        h = box_rotl64(a[0], 1) + box_rotl64(a[1], 7) +
            box_rotl64(a[2], 12) + box_rotl64(a[3], 18);
        for (int i = 0; i < 4; i ++) {
            h = (h ^ box_xxh64_round(0, a[i])) * p1 + p4;
        }
    }

    h += size;
    while (left >= 8) {
        uint64_t word;
        memcpy(&word, bytes, sizeof(word));
        h = box_rotl64(h ^ box_xxh64_round(0, word), 27) * p1 + p4;
        bytes += 8;
        left -= 8;
    }

    if (left >= 4) {
        uint32_t word;
        memcpy(&word, bytes, sizeof(word));
        h = box_rotl64(h ^ (word * p1), 23) * p2 + p3;
        bytes += 4;
        left -= 4;
    }

    for (size_t i = 0; i < left; i ++) {
        h = box_rotl64(h ^ (bytes[i] * p5), 11) * p1;
    }

    h = (h ^ (h >> 33)) * p2;
    h = (h ^ (h >> 29)) * p3;

    return h ^ (h >> 32);
}
