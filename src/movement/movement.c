/**
 * @file movement/movement.c
 * @brief Integrates Velocity and AngularVelocity into Position and Rotation, moves
 * PathFollow entities along their Path3D and pans Pan entities (pan.c).
 */

#define BOX_MOVEMENT_IMPL
#include <box.h>
#include <math.h>
#include "pan.h"

/** Followers whose missing path was logged, the context of the PathFollow system */
typedef struct box_path_follow_errors_t {
    ecs_map_t errors; /**< Follower to the path that its error was logged for */
} box_path_follow_errors_t;

/** Add velocity times the game delta, or the world delta with UnscaledTime, to positions.
 *
 * @param it Iterator over moving entities
 */
static void BoxIntegrateVelocity(
    ecs_iter_t *it)
{
    Position *p = ecs_field(it, Position, 0);
    Velocity *v = ecs_field(it, Velocity, 1);
    float dt = ecs_field_is_set(it, 2) ? it->delta_time : box_game_delta(it->world);

    for (int32_t i = 0; i < it->count; i ++) {
        p[i].x += v[i].x * dt;
        p[i].y += v[i].y * dt;
        p[i].z += v[i].z * dt;
    }
}

/** Add angular velocity times the game delta, or the world delta with UnscaledTime, to
 * rotations.
 *
 * @param it Iterator over rotating entities
 */
static void BoxIntegrateAngularVelocity(
    ecs_iter_t *it)
{
    Rotation *r = ecs_field(it, Rotation, 0);
    AngularVelocity *v = ecs_field(it, AngularVelocity, 1);
    float dt = ecs_field_is_set(it, 2) ? it->delta_time : box_game_delta(it->world);

    for (int32_t i = 0; i < it->count; i ++) {
        r[i].x += v[i].x * dt;
        r[i].y += v[i].y * dt;
        r[i].z += v[i].z * dt;
    }
}

/** Scroll Parallax scenery along -X by its share of the ParallaxScroll speed over the game delta,
 * or the world delta with UnscaledTime, and wrap it around.
 *
 * @param it Iterator over the scenery, with the ParallaxScroll singleton
 */
static void BoxParallax(
    ecs_iter_t *it)
{
    Position *p = ecs_field(it, Position, 0);
    const Parallax *px = ecs_field(it, Parallax, 1);
    const ParallaxScroll *scroll = ecs_field(it, ParallaxScroll, 2);
    float dt = ecs_field_is_set(it, 3) ? it->delta_time : box_game_delta(it->world);
    float step = scroll->speed * dt;

    for (int32_t i = 0; i < it->count; i ++) {
        p[i].x -= step * px[i].factor;
        if (px[i].wrap_span > 0 && p[i].x < px[i].wrap_min) {
            p[i].x += px[i].wrap_span;
        }
    }
}

/** Free the context of the PathFollow system.
 *
 * @param ptr The context
 */
static void box_path_follow_errors_free(
    void *ptr)
{
    box_path_follow_errors_t *errors = ptr;
    ecs_map_fini(&errors->errors);
    ecs_os_free(errors);
}

/** Log once that a follower has no valid path.
 *
 * @param world The world
 * @param cache The cache
 * @param follower The entity with the PathFollow
 * @param path The path entity of the PathFollow
 */
static void box_path_follow_error(
    const ecs_world_t *world,
    box_path_follow_errors_t *cache,
    ecs_entity_t follower,
    ecs_entity_t path)
{
    ecs_map_val_t *reported = ecs_map_get(&cache->errors, follower);
    if (!reported || *reported != path) {
        *ecs_map_ensure(&cache->errors, follower) = path;
        char *name = ecs_get_path(world, follower);
        char *path_name = path && ecs_is_alive(world, path) ?
            ecs_get_path(world, path) : NULL;
        ecs_err("PathFollow of '%s': path '%s' has no valid Path3D", name,
            path_name ? path_name : "<none>");
        ecs_os_free(path_name);
        ecs_os_free(name);
    }
}

/** Wrap, clamp or reflect a distance into the path according to the mode.
 *
 * @param mode The mode
 * @param total The length of the path, greater than zero
 * @param distance The distance, updated
 * @param speed The speed, its sign flipped by PingPong when it reflects an odd number of times
 */
static void box_path_follow_limit(
    PathFollowMode mode,
    float total,
    float *distance,
    float *speed)
{
    float d = *distance;
    if (mode == PathFollowLoop) {
        d = fmodf(d, total);
        if (d < 0) {
            d += total;
        }

        if (d >= total) {
            d = 0;
        }
    } else if (mode == PathFollowPingPong) {
        if (d < 0 || d > total) {
            double n = floor((double)d / total);
            double r = (double)d - n * total;
            if (fmod(fabs(n), 2.0) == 1.0) {
                d = (float)(total - r);
                *speed = -*speed;
            } else {
                d = (float)r;
            }
        }
    } else {
        d = glm_clamp(d, 0, total);
    }

    *distance = glm_clamp(d, 0, total);
}

/** Convert a tangent to a Rotation that looks down -Z along it with +Y up, +X up when the
 * tangent is along Y.
 *
 * @param tangent The tangent, not zero
 * @param r Receives the rotation
 */
static void box_path_follow_orient(
    const vec3 tangent,
    Rotation *r)
{
    vec3 t;
    glm_vec3_normalize_to(ECS_CONST_CAST(float*, tangent), t);
    float horizontal = sqrtf(t[0] * t[0] + t[2] * t[2]);
    r->x = atan2f(t[1], horizontal);
    if (horizontal > 1e-6f) {
        r->y = atan2f(-t[0], -t[2]);
    } else {
        r->y = t[1] > 0 ? GLM_PI_2f : -GLM_PI_2f;
    }

    r->z = 0;
}

/** Move PathFollow entities along their path by the game delta, or the world delta with
 * UnscaledTime.
 *
 * @param it Iterator over following entities
 */
static void BoxPathFollowSystem(
    ecs_iter_t *it)
{
    box_path_follow_errors_t *cache = it->ctx;
    Position *p = ecs_field(it, Position, 0);
    PathFollow *f = ecs_field(it, PathFollow, 1);
    Rotation *r = ecs_field(it, Rotation, 2);
    float dt = ecs_field_is_set(it, 3) ? it->delta_time : box_game_delta(it->world);

    for (int32_t i = 0; i < it->count; i ++) {
        ecs_entity_t e = it->entities[i];
        const box_path_arc_t *table = f[i].path && ecs_is_alive(it->world, f[i].path) &&
            ecs_has(it->world, f[i].path, Path3D) ?
            box_path_arc_get(it->world, f[i].path) : NULL;
        if (!table || !table->valid) {
            box_path_follow_error(it->world, cache, e, f[i].path);
            continue;
        }

        if (ecs_map_count(&cache->errors)) {
            ecs_map_remove(&cache->errors, e);
        }

        float distance = f[i].distance;
        float speed = f[i].speed;
        if (!isfinite(distance)) {
            distance = 0;
        }

        if (isfinite(speed)) {
            distance += speed * dt;
        }

        vec3 point, tangent;
        if (table->total > 0) {
            box_path_follow_limit(f[i].mode, table->total, &distance, &speed);
        } else {
            distance = 0;
        }

        box_path_arc_eval(table, distance, point, tangent);

        f[i].distance = distance;
        f[i].speed = speed;
        p[i].x = (double)point[0] + f[i].offset[0];
        p[i].y = (double)point[1] + f[i].offset[1];
        p[i].z = (double)point[2] + f[i].offset[2];

        if (f[i].orient && glm_vec3_norm2(tangent) > 1e-12f) {
            if (speed < 0) {
                glm_vec3_negate(tangent);
            }

            Rotation rotation;
            box_path_follow_orient(tangent, &rotation);
            if (r) {
                r[i] = rotation;
            } else {
                ecs_set_ptr(it->stage, e, Rotation, &rotation);
            }
        }
    }
}

void BoxMovementImport(
    ecs_world_t *world)
{
    ECS_MODULE(world, BoxMovement);
    ECS_IMPORT(world, BoxTransform);
    ECS_IMPORT(world, BoxGeometry);

    ECS_META_COMPONENT(world, Velocity);
    ECS_META_COMPONENT(world, AngularVelocity);
    ECS_META_COMPONENT(world, PathFollowMode);
    ECS_META_COMPONENT(world, PathFollow);
    ECS_META_COMPONENT(world, Pan);
    ECS_META_COMPONENT(world, Parallax);
    ECS_META_COMPONENT(world, ParallaxScroll);
    ecs_singleton_add(world, ParallaxScroll);

    ecs_add_pair(world, ecs_id(Velocity), EcsWith, DynamicTransform);
    ecs_add_pair(world, ecs_id(AngularVelocity), EcsWith, DynamicTransform);
    ecs_add_pair(world, ecs_id(Velocity), EcsWith, ecs_id(Position));
    ecs_add_pair(world, ecs_id(AngularVelocity), EcsWith, ecs_id(Rotation));
    ecs_add_pair(world, ecs_id(PathFollow), EcsWith, DynamicTransform);
    ecs_add_pair(world, ecs_id(PathFollow), EcsWith, ecs_id(Position));
    ecs_add_pair(world, ecs_id(Pan), EcsWith, DynamicTransform);
    ecs_add_pair(world, ecs_id(Pan), EcsWith, ecs_id(Rotation));
    ecs_add_pair(world, ecs_id(Parallax), EcsWith, DynamicTransform);
    ecs_add_pair(world, ecs_id(Parallax), EcsWith, ecs_id(Position));

    box_movement_pan_import(world);

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "IntegrateVelocity" }),
        .query.terms = {
            { .id = ecs_id(Position), .inout = EcsInOut },
            { .id = ecs_id(Velocity), .inout = EcsIn },
            { .id = UnscaledTime, .oper = EcsOptional, .inout = EcsInOutNone }
        },
        .phase = EcsOnUpdate,
        .callback = BoxIntegrateVelocity
    });

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "IntegrateAngularVelocity" }),
        .query.terms = {
            { .id = ecs_id(Rotation), .inout = EcsInOut },
            { .id = ecs_id(AngularVelocity), .inout = EcsIn },
            { .id = UnscaledTime, .oper = EcsOptional, .inout = EcsInOutNone }
        },
        .phase = EcsOnUpdate,
        .callback = BoxIntegrateAngularVelocity
    });

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "ScrollParallax" }),
        .query.terms = {
            { .id = ecs_id(Position), .src.id = EcsSelf, .inout = EcsInOut },
            { .id = ecs_id(Parallax), .src.id = EcsSelf, .inout = EcsIn },
            { .id = ecs_id(ParallaxScroll), .src.id = ecs_id(ParallaxScroll), .inout = EcsIn },
            { .id = UnscaledTime, .oper = EcsOptional, .inout = EcsInOutNone }
        },
        .phase = EcsPostUpdate,
        .callback = BoxParallax
    });

    box_path_follow_errors_t *errors = ecs_os_calloc_t(box_path_follow_errors_t);
    ecs_map_init(&errors->errors, NULL);

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "FollowPath" }),
        .query.terms = {
            { .id = ecs_id(Position), .inout = EcsOut },
            { .id = ecs_id(PathFollow), .inout = EcsInOut },
            { .id = ecs_id(Rotation), .inout = EcsOut, .oper = EcsOptional },
            { .id = UnscaledTime, .oper = EcsOptional, .inout = EcsInOutNone }
        },
        .phase = EcsOnUpdate,
        .callback = BoxPathFollowSystem,
        .ctx = errors,
        .ctx_free = box_path_follow_errors_free
    });
}
