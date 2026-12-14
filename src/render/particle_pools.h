/**
 * @file render/particle_pools.h
 * @brief The pools of the particle extract: ranges of one arena buffer, the deaths that free
 * their slots and the mesh tables the EmitterMesh pools share.
 */

#ifndef BOX_RENDER_PARTICLE_POOLS_H
#define BOX_RENDER_PARTICLE_POOLS_H

#include "particles.h"
#include "particle_rows.h"
#include "../particle/simulate.h"

/** When a particle dies and the slot it frees */
typedef struct box_particle_death_t {
    uint64_t clock;         /**< Clock of the pool at which its age reaches its lifetime */
    uint32_t slot;          /**< Slot of the particle */
    uint32_t pad;           /**< Unused */
} box_particle_death_t;

/** A free range of the arena */
typedef struct box_particle_range_t {
    uint32_t base;          /**< First slot of the range */
    uint32_t slots;         /**< Slots of the range */
} box_particle_range_t;

/** The pool of an emitter and the accounting of its particles */
typedef struct box_particle_pool_t {
    ecs_entity_t entity;    /**< Entity with the ParticleEmitter */
    ecs_entity_t scene;     /**< Scene of the emitter in this frame */
    int32_t max;            /**< Clamped ParticleEmitter.max the pool was made for */
    uint32_t range;         /**< Slots of its range of the arena, 0 for none */
    uint32_t base;          /**< First slot of the pool in the arena */
    uint32_t capacity;      /**< Particle slots of the pool */
    bool card;              /**< The pool keeps the card words of ParticleCard after its
                             *   particle slots */
    bool fresh;             /**< The range was not cleared on the backend yet */
    bool seen;              /**< The emitter is enabled in this frame */
    bool kept;              /**< The emitter of an effect instance was disabled, so the pool
                             *   was kept, emptied when the emitter is enabled again */
    uint64_t clock;         /**< Microseconds the pool has run */
    double carry;           /**< Fraction of a particle owed to the next frame */
    uint64_t time;          /**< Microseconds the emitter has played, ParticlePlayback.time */
    bool started;           /**< A frame played since the playback clock was zeroed */
    bool stopped;           /**< ParticleStopped since the last frame it played */
    bool curved;            /**< The emitter had ParticleCurves or ParticleMotion in the last
                             *   frame; else the extract reads neither curves nor motion */
    bool clocks_stale;      /**< ParticleTimeline or ParticleLight was set since rate_valid,
                             *   speed_valid and light_valid were checked */
    bool rate_valid;        /**< The rate curve of its ParticleTimeline is valid */
    bool speed_valid;       /**< The speed curve of its ParticleTimeline is valid */
    bool light_valid;       /**< The curve of its ParticleLight is valid */
    uint32_t next;          /**< Spawn index of the next particle */
    int32_t live;           /**< Particles alive */
    uint32_t used;          /**< Slots from the start that were handed out */
    ecs_vec_t deaths;       /**< box_particle_death_t, a heap by clock and slot */
    ecs_vec_t free_slots;   /**< uint32_t, slots below used whose particle died */
    uint32_t table;         /**< Index of its shared mesh table plus one, 0 for none */
    int32_t points;         /**< Points of the mesh table */
    bool table_built;       /**< The table matches the key below */
    ecs_entity_t table_source; /**< Entity the table was sampled from */
    uint32_t table_mesh;    /**< Mesh handle the table was sampled from */
    vec3 table_scale;       /**< Shape scale the table was sampled with */
    uint32_t table_seed;    /**< Seed the table was sampled with */
    dvec3 last_position;    /**< World position of the emitter in the last frame */
    dvec3 origin;           /**< Render origin its world space particles are relative to on
                             *   the GPU, which they move by when it moves */
    bool has_last;          /**< last_position holds a position */
    bool linger;            /**< ParticleEmitter.linger of the last frame the emitter was seen */
    box_render_particle_space_t space; /**< Space its particles were spawned in */
    ecs_entity_t mover;     /**< Mover a BOX_RENDER_PARTICLE_MOVER pool rides */
    bool lingering;         /**< The emitter was deleted and the pool runs out its particles */
    bool orphan;            /**< The emitter lost the record that held the pool */
    uint64_t faded;         /**< Microseconds of stopped frames since the emitter stopped, the
                             *   fade of its ParticleLight */
    double frame[3];        /**< World displacement of the frame of reference since the last
                             *   frame without particles to move: the drift times the seconds
                             *   of every frame they moved */
    vec3 acceleration;      /**< ParticleEmitter.acceleration of the last frame of a linger
                             *   emitter */
    ecs_entity_t forces;    /**< ParticleEmitter.forces of that frame */
    ParticleForces own;     /**< ParticleForces of the emitter entity in that frame */
    float scale;            /**< Uniform world scale of the emitter in that frame */
    bool has_own;           /**< The emitter entity had ParticleForces in that frame */
    box_render_particle_pool_t entry; /**< The pool of the last frame of a lingering emitter
                             *   in the packet, which a lingering pool runs again */
    box_particle_rows_use_t curves; /**< Rows of the curve table its curves use */
    box_particle_rows_motion_t motion; /**< Rows of the curve table its ParticleMotion uses */
} box_particle_pool_t;

/** A mesh table that the EmitterMesh pools of the same shape and seed share, a slot of
 * BOX_PARTICLE_MESH_POINTS points of the table buffer */
typedef struct box_particle_table_t {
    uint32_t mesh;          /**< Mesh handle it was sampled from */
    vec3 scale;             /**< Shape scale it was sampled with */
    uint32_t seed;          /**< Seed it was sampled with */
    int32_t points;         /**< Points sampled */
    int32_t refs;           /**< Pools that use it, 0 for a free slot */
} box_particle_table_t;

/** Main thread state of the particle extract */
typedef struct box_render_particles_t {
    ecs_query_t *emitters;  /**< ParticleEmitter, its record, WorldTransform, Scene(self|up),
                             *   Playback, Curves, Appearance, ParticleLight, Point/SpotLight(self),
                             *   Timeline, Motion, Forces, Collision; NULL without box.particle */
    ecs_query_t *burst_query; /**< ParticleBurst and ParticleEmitter(self|up), NULL without
                             *   box.particle */
    ecs_vec_t bursts;       /**< box_particle_burst_t of the frame, sorted by emitter */
    ecs_vec_t pools;        /**< box_particle_pool_t*, held by the record of their emitter
                             *   until it is removed */
    ecs_vec_t free_ranges;  /**< box_particle_range_t, the free ranges of the arena by base,
                             *   none adjacent */
    uint32_t arena_used;    /**< Slots of the arena the ranges of the pools take */
    uint32_t arena_capacity; /**< Slots of the arena buffer sent to the backend */
    bool arena_full;        /**< A pool found no range since a range was last given out */
    ecs_vec_t tables;       /**< box_particle_table_t, a slot of the table buffer each */
    uint32_t table_capacity; /**< Tables the table buffer sent to the backend holds */
    ecs_vec_t points;       /**< box_particle_point_t, the table being sampled */
    int32_t generation;         /**< Generation of the packets the state was sent with */
    box_particle_rows_t curves; /**< The curve table */
} box_render_particles_t;

/** Get the slots of the pool of a number of particles: a power of two, at least
 * BOX_PARTICLE_CLASS_MIN.
 *
 * @param max Particles alive at once, 1 to BOX_PARTICLE_MAX
 * @return The slots
 */
uint32_t box_particles_class(
    int32_t max);

/** Destroy the arena once no pool holds a range of it and the mesh tables once no pool reads
 * one, so a world without emitters keeps no particle memory.
 *
 * @param s The state
 * @param p The packet, receives the destroys
 */
void box_particles_arena_release(
    box_render_particles_t *s,
    box_render_packet_t *p);

/** Get the slots of the range of a pool: its particle slots, and for a ParticleCard pool the
 * slots of its card words after them.
 *
 * @param pool The pool, its capacity and card set
 * @return The slots
 */
uint32_t box_particles_range_slots(
    const box_particle_pool_t *pool);

/** Give a pool a range of the arena: the start of the first free range that holds it, the
 * arena growing until one does.
 *
 * @param s The state
 * @param p The packet, receives the arena when it grows
 * @param pool The pool, its capacity and card set
 * @return Whether the pool got a range, false when the largest arena has no room for it
 */
bool box_particles_range_alloc(
    box_render_particles_t *s,
    box_render_packet_t *p,
    box_particle_pool_t *pool);

/** Return the range of a pool to the free ranges of the arena.
 *
 * @param s The state
 * @param pool The pool
 */
void box_particles_range_free(
    box_render_particles_t *s,
    box_particle_pool_t *pool);

/** Forget every particle of a pool, as if it was just made.
 *
 * @param pool The pool
 */
void box_particles_empty(
    box_particle_pool_t *pool);

/** Release the shared mesh table of a pool.
 *
 * @param s The state
 * @param p The packet
 * @param pool The pool
 */
void box_particles_table_free(
    box_render_particles_t *s,
    box_render_packet_t *p,
    box_particle_pool_t *pool);

/** Make the pool of an emitter, without a range of the arena yet.
 *
 * @param s The state
 * @param e The emitter
 * @param max Clamped ParticleEmitter.max, at least 1
 * @param card The emitter draws ParticleCard, which keeps card words
 * @return The pool
 */
box_particle_pool_t* box_particles_pool_new(
    box_render_particles_t *s,
    ecs_entity_t e,
    int32_t max,
    bool card);

/** Free a pool, its range and its table, which the record of its emitter no longer holds.
 *
 * @param s The state
 * @param p The packet, NULL when the backend lost them anyway
 * @param index Index of the pool
 */
void box_particles_pool_free(
    box_render_particles_t *s,
    box_render_packet_t *p,
    int32_t index);

/** Forget every pool, range and table, for a backend that does not have them.
 *
 * @param s The state
 */
void box_particles_reset_backend(
    box_render_particles_t *s);

/** Sample the mesh table of an EmitterMesh again when its source, its shape or its seed
 * changed, and send it.
 *
 * @param world The world
 * @param s The state
 * @param p The packet
 * @param pool The pool
 * @param e The emitter
 * @param emitter The emitter values
 */
void box_particles_table_update(
    ecs_world_t *world,
    box_render_particles_t *s,
    box_render_packet_t *p,
    box_particle_pool_t *pool,
    ecs_entity_t e,
    const ParticleEmitter *emitter);

/** Free the slots of the particles of a pool whose age reached their lifetime by the clock.
 *
 * @param pool The pool
 */
void box_particles_retire(
    box_particle_pool_t *pool);

/** Spawn particles into free slots of a pool, the slots of particles that died first.
 *
 * @param pool The pool
 * @param emitter The emitter values
 * @param count Particles to spawn, at most the free slots of the pool
 * @param life_min Shortest lifetime in microseconds
 * @param life_span Microseconds the longest lifetime is above life_min
 * @param out Receives the slot of each spawn
 */
void box_particles_spawn(
    box_particle_pool_t *pool,
    const ParticleEmitter *emitter,
    uint32_t count,
    uint32_t life_min,
    uint32_t life_span,
    uint32_t *out);

#endif
