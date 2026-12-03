/**
 * @file bunnyhopper.c
 * @brief The bunnyhopper module: components, systems and script functions of the endless runner.
 *
 * The systems of EcsOnUpdate run in the order they are registered; those that only run while
 * playing are children of the Gameplay scope, which an observer of BunnyGameState enables only
 * in Playing. restart() reloads run.flecs to start a new run.
 */

#define BUNNYHOPPER_IMPL
#include "game.h"
#include <math.h>

/** Carrots that pass the bunny before the run gets faster */
#define BUNNY_SPEED_UP_CARROTS (5)

/** Speed a run gains every BUNNY_SPEED_UP_CARROTS carrots */
#define BUNNY_SPEED_UP (2.0f)

/** Back of the bunny's collision box from its x, the box runs from x - 0.55 to x + 0.8 */
#define BUNNY_BOX_BACK (0.55f)

/** Front of the bunny's collision box from its x */
#define BUNNY_BOX_FRONT (0.8f)

/** Bottom of the bunny's collision box above its y */
#define BUNNY_BOX_BOTTOM (0.05f)

/** Top of the bunny's collision box above its y */
#define BUNNY_BOX_TOP (1.3f)

/** Fraction of a carrot's width that collides */
#define BUNNY_CARROT_HIT_WIDTH (0.85f)

/** Fraction of a carrot's height that collides */
#define BUNNY_CARROT_HIT_HEIGHT (0.9f)

/** Check whether the run is in a state.
 *
 * @param world The world
 * @param state Name of the constant of BunnyGameState, "Playing" or "Over"
 * @return Whether (BunnyGameState, state) is on the singleton
 */
static bool bunny_state_is(
    const ecs_world_t *world,
    const char *state)
{
    ecs_entity_t s = ecs_lookup_child(world, ecs_id(BunnyGameState), state);

    return ecs_has_pair(world, ecs_id(BunnyGameState), ecs_id(BunnyGameState), s);
}

/** Move the bunny with gravity, land it on the ground and tilt it with its velocity while it
 * lives. A landing after a jump of a live bunny plays the dust at its feet, the high dust when it
 * was hard. The bunny template rolls a dead bunny on its back.
 *
 * @param it Iterator over the players, with their Bunny, BunnyGame and BunnyConfig
 */
static void BunnyPhysics(
    ecs_iter_t *it)
{
    Position *p = ecs_field(it, Position, 0);
    Rotation *r = ecs_field(it, Rotation, 1);
    BunnyJump *j = ecs_field(it, BunnyJump, 2);
    BunnyPlayer *pl = ecs_field(it, BunnyPlayer, 3);
    const Bunny *b = ecs_field(it, Bunny, 4);
    const BunnyGame *g = ecs_field(it, BunnyGame, 5);
    const BunnyConfig *cfg = ecs_field(it, BunnyConfig, 6);
    float ground = cfg->ground_y;
    float gravity = cfg->gravity;
    float hard = cfg->hard_landing_velocity;
    float dt = it->delta_time;

    for (int32_t i = 0; i < it->count; i ++) {
        bool alive = !b[i].dead;
        j[i].v += gravity * dt;
        p[i].y += j[i].v * dt;
        if (p[i].y <= ground) {
            if (alive && j[i].jumps > 0) {
                ecs_entity_t dust = -j[i].v > hard ? g->dust_high : g->dust;
                box_particle_burst_at(it->world, dust, (dvec3){ p[i].x, ground, 0.0f }, 0.0f);
            }

            p[i].y = ground;
            j[i].v = 0.0f;
            j[i].jumps = 0;
            pl[i].run_phase += alive ? dt * (4.0f + g->speed * 0.9f) : 0.0f;
        }

        r[i].z = alive ? glm_clamp(j[i].v * 0.025f, -0.35f, 0.35f) : 0.0f;
    }
}

/** Swing the legs of a live bunny toward the run cycle or the jump pose, and those of a dead
 * one toward the rest pose.
 *
 * @param it Iterator over the legs, with the player, its jump and its Bunny of their ancestor
 */
static void BunnyLegs(
    ecs_iter_t *it)
{
    const BunnyLeg *leg = ecs_field(it, BunnyLeg, 0);
    Rotation *r = ecs_field(it, Rotation, 1);
    const BunnyPlayer *pl = ecs_field(it, BunnyPlayer, 2);
    const BunnyJump *j = ecs_field(it, BunnyJump, 3);
    bool alive = !ecs_field(it, Bunny, 4)->dead;
    float alpha = fminf(it->delta_time * 14.0f, 1.0f);

    for (int32_t i = 0; i < it->count; i ++) {
        float target = 0.0f;
        if (alive && j->jumps > 0) {
            target = leg[i].air_target;
        } else if (alive) {
            target = sinf(pl->run_phase + leg[i].phase) * 0.55f;
        }

        r[i].z += (target - r[i].z) * alpha;
    }
}

/** Count down the invulnerability of a hit bunny and remove it at 0.
 *
 * @param it Iterator over invulnerable entities
 */
static void BunnyInvulnerability(
    ecs_iter_t *it)
{
    BunnyInvulnerable *inv = ecs_field(it, BunnyInvulnerable, 0);

    for (int32_t i = 0; i < it->count; i ++) {
        inv[i].time_left -= it->delta_time;
        if (inv[i].time_left <= 0.0f) {
            ecs_remove(it->stage, it->entities[i], BunnyInvulnerable);
        }
    }
}

/** Scroll the carrots toward the bunny, delete and count those that passed it, playing the
 * sparkle where each one passed, and speed the run up every 5th carrot.
 *
 * @param it Iterator over the carrots, with BunnyGame and BunnyConfig
 */
static void BunnyCarrotScroll(
    ecs_iter_t *it)
{
    Position *p = ecs_field(it, Position, 0);
    BunnyGame *g = ecs_field(it, BunnyGame, 2);
    float despawn_x = ecs_field(it, BunnyConfig, 3)->despawn_x;
    float step = g->speed * it->delta_time;

    for (int32_t i = 0; i < it->count; i ++) {
        p[i].x -= step;
        if (p[i].x < despawn_x) {
            box_particle_burst_at(it->world, g->sparkle, (dvec3){ p[i].x, p[i].y, 0.0f }, 0.0f);
            ecs_delete(it->stage, it->entities[i]);
            g->carrots ++;
            if (!(g->carrots % BUNNY_SPEED_UP_CARROTS)) {
                g->speed += BUNNY_SPEED_UP;
                ecs_set(it->stage, g->player, Bunny, { .speed = g->speed });
            }

            ecs_singleton_modified(it->stage, BunnyGame);
        }
    }
}

/** Scroll the scenery with its parallax and wrap it around.
 *
 * @param it Iterator over the scenery, with BunnyGame
 */
static void BunnySceneryScroll(
    ecs_iter_t *it)
{
    Position *p = ecs_field(it, Position, 0);
    const BunnyScenery *s = ecs_field(it, BunnyScenery, 1);
    const BunnyGame *g = ecs_field(it, BunnyGame, 2);

    for (int32_t i = 0; i < it->count; i ++) {
        p[i].x -= g->speed * s[i].parallax * it->delta_time;
        if (p[i].x < s[i].wrap_min) {
            p[i].x += s[i].wrap_span;
        }
    }
}

/** Spawn a carrot at BunnyConfig.spawn_x, as a dynamic child of the carrot parent, every time
 * the world scrolled the spawn distance. Once 5 carrots passed, some are large.
 *
 * @param it Iterator with BunnyGame and BunnyConfig
 */
static void BunnySpawn(
    ecs_iter_t *it)
{
    BunnyGame *g = ecs_field(it, BunnyGame, 0);
    const BunnyConfig *cfg = ecs_field(it, BunnyConfig, 1);
    g->distance_since_spawn += g->speed * it->delta_time;
    if (g->distance_since_spawn >= g->next_spawn_distance) {
        bool large = g->carrots >= BUNNY_SPEED_UP_CARROTS &&
            box_random01(&g->seed) < cfg->large_carrot_chance;
        ecs_entity_t e = ecs_new_w_pair(it->stage, EcsChildOf, g->carrot_parent);
        ecs_add(it->stage, e, DynamicTransform);
        ecs_add_pair(it->stage, e, EcsIsA, large ? g->large_carrot : g->small_carrot);
        ecs_set(it->stage, e, Position, { cfg->spawn_x, cfg->ground_y, 0.0f });
        g->distance_since_spawn = 0.0f;
        g->next_spawn_distance = g->speed * (1.0f + box_random01(&g->seed));
        ecs_singleton_modified(it->stage, BunnyGame);
    }
}

/** Hit the bunny: play the hit effect at it, take a life, then end the run or bounce and
 * protect the bunny.
 *
 * @param world The stage the changes go through
 * @param g The game
 * @param cfg The constants of the game
 */
static void bunny_hit(
    ecs_world_t *world,
    const BunnyGame *g,
    const BunnyConfig *cfg)
{
    const Position *p = ecs_get(world, g->player, Position);
    BunnyLives *lives = ecs_get_mut(world, g->player, BunnyLives);
    box_particle_burst_at(world, g->hit, (dvec3){ p->x, p->y, 0.0f }, 0.0f);
    lives->lives_left --;
    ecs_modified(world, g->player, BunnyLives);
    if (lives->lives_left <= 0) {
        ecs_add_pair(world, ecs_id(BunnyGameState), ecs_id(BunnyGameState),
            ecs_lookup_child(world, ecs_id(BunnyGameState), "Over"));
        ecs_set(world, g->player, Bunny, { .speed = 0.0f, .dead = true });
    } else {
        ecs_set(world, g->player, BunnyJump, { cfg->jump_velocity, 1 });
        ecs_set(world, g->player, BunnyInvulnerable, { cfg->invuln_time });
    }
}

/** Check whether the bunny at a position overlaps a carrot.
 *
 * @param bunny Position of the bunny
 * @param carrot Position of the carrot
 * @param c The carrot
 * @return Whether the boxes overlap
 */
static bool bunny_overlaps(
    const Position *bunny,
    const Position *carrot,
    const BunnyCarrot *c)
{
    float half = c->half_width * BUNNY_CARROT_HIT_WIDTH;
    bool x = bunny->x + BUNNY_BOX_FRONT > carrot->x - half &&
        bunny->x - BUNNY_BOX_BACK < carrot->x + half;
    bool y = bunny->y + BUNNY_BOX_TOP > carrot->y &&
        bunny->y + BUNNY_BOX_BOTTOM < carrot->y + c->height * BUNNY_CARROT_HIT_HEIGHT;

    return x && y;
}

/** Test the bunny, unless it is invulnerable, against the carrots and hit it with the first one
 * it touches.
 *
 * @param it Iterator over the carrots
 */
static void BunnyCollision(
    ecs_iter_t *it)
{
    const BunnyGame *g = ecs_singleton_get(it->world, BunnyGame);
    const BunnyConfig *cfg = ecs_singleton_get(it->world, BunnyConfig);
    const Position *bp = ecs_get(it->world, g->player, Position);
    bool done = ecs_has(it->world, g->player, BunnyInvulnerable);

    while (!done && ecs_iter_next(it)) {
        const Position *p = ecs_field(it, Position, 0);
        const BunnyCarrot *c = ecs_field(it, BunnyCarrot, 1);
        for (int32_t i = 0; i < it->count && !done; i ++) {
            done = bunny_overlaps(bp, &p[i], ecs_field_is_self(it, 1) ? &c[i] : c);
        }

        if (done) {
            bunny_hit(it->stage, g, cfg);
        }
    }

    if (done) {
        ecs_iter_fini(it);
    }
}

/** Move the particles of the effects with the scrolling track: keep the drift of
 * BunnyGame.effect_drift at (-Bunny.speed, 0, 0), the speed of the run while the bunny lives and
 * 0 once it died.
 *
 * @param it Iterator with BunnyGame
 */
static void BunnyDrift(
    ecs_iter_t *it)
{
    const BunnyGame *g = ecs_field(it, BunnyGame, 0);
    const Bunny *bunny = ecs_get(it->world, g->player, Bunny);
    float drift = bunny ? -bunny->speed : 0.0f;
    const ParticleForces *f = ecs_get(it->world, g->effect_drift, ParticleForces);
    if (f->drift[0] != drift) {
        ParticleForces forces = *f;
        forces.drift[0] = drift;
        ecs_set_ptr(it->stage, g->effect_drift, ParticleForces, &forces);
    }
}

/** Jump, or double jump in the air, while playing and below BunnyConfig.max_jumps jumps.
 *
 * @param ctx Call context
 * @param argc Number of arguments
 * @param argv No arguments
 * @param future Resolves with whether the bunny jumped
 */
static void bunny_jump(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_script_future_t *future)
{
    ecs_world_t *world = ctx->world;
    ecs_entity_t player = ecs_singleton_get(world, BunnyGame)->player;
    const BunnyConfig *cfg = ecs_singleton_get(world, BunnyConfig);
    BunnyJump *j = ecs_get_mut(world, player, BunnyJump);
    bool result = bunny_state_is(world, "Playing") && j->jumps < cfg->max_jumps;
    (void)argc;
    (void)argv;

    if (result) {
        j->v = cfg->jump_velocity;
        j->jumps ++;
        ecs_modified(world, player, BunnyJump);
    }

    box_script_resolve_bool(future, result);
}

/** Start a new run once the game is over by reloading the script that created the carrot
 * parent (run.flecs): the reload deletes the carrots with their parent and sets the bunny,
 * BunnyGame and the state of a new run. The scenery stays where it is.
 *
 * @param ctx Call context
 * @param argc Number of arguments
 * @param argv No arguments
 * @param future Resolves with whether a new run started
 */
static void bunny_restart(
    const ecs_function_ctx_t *ctx,
    int32_t argc,
    const ecs_value_t *argv,
    ecs_script_future_t *future)
{
    ecs_world_t *world = ctx->world;
    bool result = bunny_state_is(world, "Over") && box_app_restart(world) > 0;
    (void)argc;
    (void)argv;

    box_script_resolve_bool(future, result);
}

/** Enable the gameplay systems, the children of the Gameplay scope, in Playing and disable them
 * in every other state.
 *
 * @param it Iterator over the BunnyGameState entity, whose state was set; its context is the
 * scope
 */
static void BunnyStateChange(
    ecs_iter_t *it)
{
    ecs_entity_t scope = (ecs_entity_t)(uintptr_t)it->ctx;
    ecs_entity_t state = ecs_pair_second(it->world, ecs_field_id(it, 0));
    ecs_enable(it->world, scope,
        state == ecs_lookup_child(it->world, ecs_id(BunnyGameState), "Playing"));
}

void BunnyhopperImport(
    ecs_world_t *world)
{
    ECS_MODULE(world, Bunnyhopper);
    ECS_IMPORT(world, Box);

    ECS_META_COMPONENT(world, BunnyConfig);
    ECS_META_COMPONENT(world, BunnyGameState);
    ECS_META_COMPONENT(world, BunnyGame);
    ECS_META_COMPONENT(world, Bunny);
    ECS_META_COMPONENT(world, BunnyPlayer);
    ECS_META_COMPONENT(world, BunnyJump);
    ECS_META_COMPONENT(world, BunnyLives);
    ECS_META_COMPONENT(world, BunnyInvulnerable);
    ECS_META_COMPONENT(world, BunnyLeg);
    ECS_META_COMPONENT(world, BunnyCarrot);
    ECS_META_COMPONENT(world, BunnyScenery);

    ecs_add_id(world, ecs_id(BunnyGameState), EcsExclusive);
    ecs_add_id(world, ecs_id(BunnyGameState), EcsPairIsTag);
    ecs_add_pair(world, ecs_id(BunnyPlayer), EcsWith, ecs_id(Position));
    ecs_add_pair(world, ecs_id(BunnyPlayer), EcsWith, ecs_id(Rotation));
    ecs_add_pair(world, ecs_id(BunnyPlayer), EcsWith, ecs_id(BunnyJump));
    ecs_add_pair(world, ecs_id(BunnyLeg), EcsWith, ecs_id(Rotation));
    ecs_add_pair(world, ecs_id(BunnyPlayer), EcsWith, DynamicTransform);
    ecs_add_pair(world, ecs_id(BunnyCarrot), EcsWith, DynamicTransform);
    ecs_add_pair(world, ecs_id(BunnyScenery), EcsWith, DynamicTransform);

    ecs_entity_t state = ecs_id(BunnyGameState), game = ecs_id(BunnyGame);
    ecs_entity_t config = ecs_id(BunnyConfig);
    ecs_entity_t play = ecs_entity(world, { .name = "Gameplay" });
    ecs_enable(world, play, false);

    ecs_observer(world, {
        .entity = ecs_entity(world, { .name = "BunnyStateChange" }),
        .query.terms = {{ .id = ecs_pair(state, EcsWildcard) }},
        .events = { EcsOnAdd },
        .callback = BunnyStateChange,
        .ctx = (void*)(uintptr_t)play
    });

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "BunnyPhysics" }),
        .phase = EcsOnUpdate,
        .query.terms = {
            { .id = ecs_id(Position) }, { .id = ecs_id(Rotation) },
            { .id = ecs_id(BunnyJump) }, { .id = ecs_id(BunnyPlayer) },
            { .id = ecs_id(Bunny), .inout = EcsIn },
            { .id = game, .src.id = game, .inout = EcsIn },
            { .id = config, .src.id = config, .inout = EcsIn }
        },
        .callback = BunnyPhysics
    });

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "BunnyLegs" }),
        .phase = EcsOnUpdate,
        .query.terms = {
            { .id = ecs_id(BunnyLeg), .inout = EcsIn }, { .id = ecs_id(Rotation) },
            { .id = ecs_id(BunnyPlayer), .src.id = EcsUp, .trav = EcsChildOf, .inout = EcsIn },
            { .id = ecs_id(BunnyJump), .src.id = EcsUp, .trav = EcsChildOf, .inout = EcsIn },
            { .id = ecs_id(Bunny), .src.id = EcsUp, .trav = EcsChildOf, .inout = EcsIn }
        },
        .callback = BunnyLegs
    });

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "BunnyInvulnerability", .parent = play }),
        .phase = EcsOnUpdate,
        .query.terms = {
            { .id = ecs_id(BunnyInvulnerable) }
        },
        .callback = BunnyInvulnerability
    });

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "BunnyCarrotScroll", .parent = play }),
        .phase = EcsOnUpdate,
        .query.terms = {
            { .id = ecs_id(Position), .src.id = EcsSelf },
            { .id = ecs_id(BunnyCarrot), .inout = EcsIn },
            { .id = game, .src.id = game, .inout = EcsInOut },
            { .id = config, .src.id = config, .inout = EcsIn }
        },
        .callback = BunnyCarrotScroll
    });

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "BunnySceneryScroll", .parent = play }),
        .phase = EcsOnUpdate,
        .query.terms = {
            { .id = ecs_id(Position), .src.id = EcsSelf },
            { .id = ecs_id(BunnyScenery), .src.id = EcsSelf, .inout = EcsIn },
            { .id = game, .src.id = game, .inout = EcsIn }
        },
        .callback = BunnySceneryScroll
    });

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "BunnySpawn", .parent = play }),
        .phase = EcsOnUpdate,
        .query.terms = {
            { .id = game, .src.id = game, .inout = EcsInOut },
            { .id = config, .src.id = config, .inout = EcsIn }
        },
        .callback = BunnySpawn
    });

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "BunnyCollision", .parent = play }),
        .phase = EcsOnUpdate,
        .query.terms = {
            { .id = ecs_id(Position), .src.id = EcsSelf, .inout = EcsIn },
            { .id = ecs_id(BunnyCarrot), .inout = EcsIn }
        },
        .run = BunnyCollision
    });

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "BunnyDrift" }),
        .phase = EcsOnUpdate,
        .query.terms = {
            { .id = game, .src.id = game, .inout = EcsIn }
        },
        .callback = BunnyDrift
    });

    ecs_async_function(world, {
        .name = "jump",
        .parent = ecs_id(Bunnyhopper),
        .return_type = ecs_id(ecs_bool_t),
        .callback = bunny_jump
    });

    ecs_async_function(world, {
        .name = "restart",
        .parent = ecs_id(Bunnyhopper),
        .return_type = ecs_id(ecs_bool_t),
        .callback = bunny_restart
    });
}
