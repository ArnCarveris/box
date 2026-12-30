/**
 * @file physics/trigger.c
 * @brief Places the sensors of triggers and visitors and reads what they touch (trigger.h).
 */

#include "trigger.h"

/** Category of the sensor of a trigger */
#define BOX_PHYSICS_TRIGGER_BIT (1ull << 62)

/** Category of the sensor of a visitor */
#define BOX_PHYSICS_VISITOR_BIT (1ull << 63)

/** Radius of the sensor of a visitor, which stands for a point */
#define BOX_PHYSICS_VISITOR_RADIUS (0.01f)

/** Sensors that touch one sensor of a trigger that are read at the most */
#define BOX_PHYSICS_VISITORS_MAX (64)

ECS_COMPONENT_DECLARE(PhysicsTrigger);
ECS_COMPONENT_DECLARE(PhysicsVisitor);

b3QueryFilter box_physics_solid_filter(void)
{
    b3QueryFilter result = b3DefaultQueryFilter();
    result.maskBits &= ~(BOX_PHYSICS_TRIGGER_BIT | BOX_PHYSICS_VISITOR_BIT);

    return result;
}

/** Destroy a sensor.
 *
 * @param sensors The sensors
 * @param i Which one
 */
static void box_physics_sensor_clear(
    box_physics_sensors_t *sensors,
    int32_t i)
{
    if (b3Body_IsValid(sensors->bodies[i])) {
        b3DestroyBody(sensors->bodies[i]);
    }

    sensors->bodies[i] = b3_nullBodyId;
}

/** Destroy sensors.
 *
 * @param sensors The sensors
 */
static void box_physics_sensors_clear(
    box_physics_sensors_t *sensors)
{
    for (int32_t i = 0; i < BOX_PHYSICS_SENSORS; i ++) {
        box_physics_sensor_clear(sensors, i);
    }
}

static ECS_DTOR(PhysicsTrigger, ptr, {
    box_physics_sensors_clear(&ptr->sensors);
})

static ECS_MOVE(PhysicsTrigger, dst, src, {
    if (dst != src) {
        box_physics_sensors_clear(&dst->sensors);
        *dst = *src;
        ecs_os_zeromem(src);
    }
})

static ECS_COPY(PhysicsTrigger, dst, src, {
    box_physics_sensors_clear(&dst->sensors);
    *dst = (PhysicsTrigger){ .radius = src->radius, .other = src->other };
})

static ECS_DTOR(PhysicsVisitor, ptr, {
    box_physics_sensors_clear(&ptr->sensors);
})

static ECS_MOVE(PhysicsVisitor, dst, src, {
    if (dst != src) {
        box_physics_sensors_clear(&dst->sensors);
        *dst = *src;
        ecs_os_zeromem(src);
    }
})

static ECS_COPY(PhysicsVisitor, dst, src, {
    (void)src;
    box_physics_sensors_clear(&dst->sensors);
    ecs_os_zeromem(dst);
})

/** Create a sensor.
 *
 * @param world The world
 * @param e Its entity
 * @param space The space
 * @param at Where it is in the frame of the space
 * @param radius Its radius
 * @param own Its category
 * @param other Category it touches
 * @return Its body
 */
static b3BodyId box_physics_sensor_create(
    ecs_world_t *world,
    ecs_entity_t e,
    int32_t space,
    b3Pos at,
    float radius,
    uint64_t own,
    uint64_t other)
{
    b3BodyDef body = b3DefaultBodyDef();
    b3ShapeDef shape = b3DefaultShapeDef();
    body.position = at;
    body.userData = (void*)(uintptr_t)(uint32_t)e;
    shape.isSensor = true;
    shape.enableSensorEvents = true;
    shape.filter.categoryBits = own;
    shape.filter.maskBits = other;
    b3BodyId result = b3CreateBody(box_physics_space_world(world, space), &body);
    b3CreateSphereShape(result, &shape, &(b3Sphere){ b3Vec3_zero, radius });
    ecs_singleton_get_mut(world, PhysicsState)->senses = true;

    return result;
}

/** Place the sensors at an entity, one in each space it is in.
 *
 * @param world The world
 * @param sensors The sensors
 * @param first The first of the two that are at the entity
 * @param e The entity that has the sensors
 * @param at The entity they are at, 0 for none
 * @param radius Their radius, 0 for none
 * @param own Their category
 * @param other Category they touch
 */
static void box_physics_sensors_place(
    ecs_world_t *world,
    box_physics_sensors_t *sensors,
    int32_t first,
    ecs_entity_t e,
    ecs_entity_t at,
    float radius,
    uint64_t own,
    uint64_t other)
{
    WorldTransform buf;
    const WorldTransform *t = at && radius > 0 ? box_transform_world(world, at, &buf) : NULL;
    int32_t spaces[2] = { -1, -1 };
    if (t) {
        box_physics_spaces_of(world, at, spaces);
    }

    for (int32_t i = first; i < first + 2; i ++) {
        int32_t space = spaces[i - first];
        bool exists = b3Body_IsValid(sensors->bodies[i]);
        if (exists && (space != sensors->spaces[i] || radius != sensors->radius)) {
            box_physics_sensor_clear(sensors, i);
            exists = false;
        }

        if (space >= 0) {
            b3WorldTransform frame;
            b3Pos p = { t->position[0], t->position[1], t->position[2] };
            if (box_physics_space_frame(world, space, false, &frame)) {
                p = b3OffsetPos(b3Pos_zero, b3InvTransformWorldPoint(frame, p));
            }

            if (!exists) {
                sensors->bodies[i] = box_physics_sensor_create(world, e, space, p, radius, own,
                    other);
            } else if (b3LengthSquared(b3SubPos(p, b3Body_GetPosition(sensors->bodies[i]))) > 0) {
                b3Body_SetTransform(sensors->bodies[i], p, b3Quat_identity);
            }
        }

        sensors->spaces[i] = space;
    }
}

/** Place the sensors of triggers.
 *
 * @param it The iterator
 */
static void BoxPhysicsTriggers(
    ecs_iter_t *it)
{
    PhysicsTrigger *triggers = ecs_field(it, PhysicsTrigger, 0);
    for (int32_t i = 0; i < it->count; i ++) {
        PhysicsTrigger *t = &triggers[i];
        ecs_entity_t e = it->entities[i];
        ecs_entity_t other = t->other && ecs_is_alive(it->world, t->other) ? t->other : 0;
        box_physics_sensors_place(it->world, &t->sensors, 0, e, e, t->radius,
            BOX_PHYSICS_TRIGGER_BIT, BOX_PHYSICS_VISITOR_BIT);
        box_physics_sensors_place(it->world, &t->sensors, 2, e, other, t->radius,
            BOX_PHYSICS_TRIGGER_BIT, BOX_PHYSICS_VISITOR_BIT);
        t->sensors.radius = t->radius;
    }
}

/** Place the sensors of visitors.
 *
 * @param it The iterator
 */
static void BoxPhysicsVisitors(
    ecs_iter_t *it)
{
    PhysicsVisitor *visitors = ecs_field(it, PhysicsVisitor, 0);
    for (int32_t i = 0; i < it->count; i ++) {
        ecs_entity_t e = it->entities[i];
        box_physics_sensors_place(it->world, &visitors[i].sensors, 0, e, e,
            BOX_PHYSICS_VISITOR_RADIUS, BOX_PHYSICS_VISITOR_BIT, BOX_PHYSICS_TRIGGER_BIT);
        visitors[i].sensors.radius = BOX_PHYSICS_VISITOR_RADIUS;
    }
}

int32_t box_physics_trigger_visitors(
    const ecs_world_t *world,
    const PhysicsTrigger *trigger,
    ecs_entity_t *out,
    int32_t max)
{
    int32_t result = 0;
    for (int32_t i = 0; i < BOX_PHYSICS_SENSORS; i ++) {
        b3ShapeId shape, found[BOX_PHYSICS_VISITORS_MAX];
        b3BodyId body = trigger->sensors.bodies[i];
        int32_t count = b3Body_IsValid(body) && b3Body_GetShapes(body, &shape, 1) ?
            b3Shape_GetSensorData(shape, found, BOX_PHYSICS_VISITORS_MAX) : 0;
        for (int32_t k = 0; k < count && result < max; k ++) {
            uintptr_t low = b3Shape_IsValid(found[k]) ?
                (uintptr_t)b3Body_GetUserData(b3Shape_GetBody(found[k])) : 0;
            ecs_entity_t e = low ? ecs_get_alive(world, (ecs_entity_t)low) : 0;
            if (e) {
                out[result ++] = e;
            }
        }
    }

    return result;
}

void box_physics_triggers_import(
    ecs_world_t *world)
{
    ECS_COMPONENT_DEFINE(world, PhysicsTrigger);
    ecs_set_hooks(world, PhysicsTrigger, {
        .ctor = flecs_default_ctor,
        .dtor = ecs_dtor(PhysicsTrigger),
        .move = ecs_move(PhysicsTrigger),
        .copy = ecs_copy(PhysicsTrigger)
    });
    ECS_COMPONENT_DEFINE(world, PhysicsVisitor);
    ecs_set_hooks(world, PhysicsVisitor, {
        .ctor = flecs_default_ctor,
        .dtor = ecs_dtor(PhysicsVisitor),
        .move = ecs_move(PhysicsVisitor),
        .copy = ecs_copy(PhysicsVisitor)
    });

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "PhysicsTriggers" }),
        .phase = EcsPreStore,
        .query.terms = {{ .id = ecs_id(PhysicsTrigger) }},
        .callback = BoxPhysicsTriggers
    });
    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "PhysicsVisitors" }),
        .phase = EcsPreStore,
        .query.terms = {{ .id = ecs_id(PhysicsVisitor) }},
        .callback = BoxPhysicsVisitors
    });
}
