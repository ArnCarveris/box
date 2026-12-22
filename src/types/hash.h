/**
 * @file types/hash.h
 * @brief Seeded hashing for meshes, draw batches and texture graphs.
 */

#ifndef BOX_TYPES_HASH_H
#define BOX_TYPES_HASH_H

#include <stddef.h>
#include <stdint.h>

/** Hash a byte sequence with XXH64.
 *
 * @param seed Random seed
 * @param data Input bytes
 * @param size Number of input bytes
 * @return Seeded hash
 */
uint64_t box_xxh64(
    uint64_t seed,
    const void *data,
    size_t size);

#endif
