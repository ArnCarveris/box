/**
 * @file portal/sensor.c
 * @brief Notices actors that come near: a PortalSensor is near while a PortalActor of its scene
 * is within its radius, which a trigger of the physics notices (physics/trigger.h).
 *
 * The sensor writes near only when it changes, with an OnSet, so scripts that read it (a door
 * template) run again only then. The OnSets are emitted after the sensors were iterated, outside
 * of readonly mode, as the scripts they run may change the entities of the sensors.
 */

#include "portal.h"
#include "../physics/trigger.h"

/** Actors near one sensor that are looked at, at most */
#define BOX_PORTAL_ACTORS_MAX (64)

/** Get the portal at the far end of a warp. A warp is one doorway, so the sensor of one end notices
 * actors at the other: the door of the end an actor went through stays open for it to come back.
 *
 * @param index The portal index, NULL for none
 * @param e The entity of the sensor
 * @return The portal its portal links to, 0 when it is no warp
 */
static ecs_entity_t box_portal_sensor_far(
    const box_portal_index_t *index,
    ecs_entity_t e)
{
    int32_t at = index ? box_portal_index_portal(index, e) : -1;
    const box_portal_portal_t *p = at >= 0
        ? ecs_vec_get_t(&index->portals, box_portal_portal_t, at)
        : NULL;

    return p && p->link >= 0
        ? ecs_vec_get_t(&index->portals, box_portal_portal_t, p->link)->entity
        : 0;
}

/** Check whether a trigger noticed an actor of the scene it is in. What has a RigidBody goes
 * through openings as one but opens none, or a thing left at a door would hold it open, unless it
 * is a craft that someone drives (DriveControls).
 *
 * @param world The world
 * @param e The entity of the sensor
 * @param trigger Its trigger
 * @return Whether it did
 */
static bool box_portal_sensor_near(
    const ecs_world_t *world,
    ecs_entity_t e,
    const PhysicsTrigger *trigger)
{
    ecs_entity_t actors[BOX_PORTAL_ACTORS_MAX];
    ecs_entity_t scene = box_view_scene_of(world, e);
    int32_t count = box_physics_trigger_visitors(world, trigger, actors, BOX_PORTAL_ACTORS_MAX);
    bool result = false;
    int32_t i;

    for (i = 0; i < count && !result; i ++) {
        const DriveControls *controls = ecs_get(world, actors[i], DriveControls);
        result = ecs_has_id(world, actors[i], PortalActor) &&
            (!ecs_has(world, actors[i], RigidBody) || (controls && controls->driven)) &&
            !ecs_has_id(world, actors[i], EcsDisabled) &&
            box_view_scene_of(world, actors[i]) == scene;
    }

    return result;
}

/** Read what the triggers of the sensors of the world noticed.
 *
 * @param it The system iterator
 */
static void BoxPortalSensors(
    ecs_iter_t *it)
{
    ecs_vec_t *changed = it->ctx;
    const box_portal_index_t *index = NULL;
    bool found = false;
    int32_t k;

    ecs_vec_clear(changed);

    while (ecs_query_next(it)) {
        PortalSensor *sensors = ecs_field(it, PortalSensor, 0);
        PhysicsTrigger *triggers = ecs_field(it, PhysicsTrigger, 1);
        int32_t i;

        if (!found) {
            index = box_portal_index(it->world);
            found = true;
        }

        for (i = 0; i < it->count; i ++) {
            ecs_entity_t e = it->entities[i];
            bool near = sensors[i].radius > 0 &&
                box_portal_sensor_near(it->world, e, &triggers[i]);

            triggers[i].radius = sensors[i].radius;
            triggers[i].other = box_portal_sensor_far(index, e);

            if (near != sensors[i].near) {
                sensors[i].near = near;
                *ecs_vec_append_t(NULL, changed, ecs_entity_t) = e;
            }
        }
    }

    for (k = 0; k < ecs_vec_count(changed); k ++) {
        ecs_modified(it->world, *ecs_vec_get_t(changed, ecs_entity_t, k), PortalSensor);
    }
}

/** Free the list of the sensor system.
 *
 * @param ctx The list of changed sensors
 */
static void box_portal_sensors_free(
    void *ctx)
{
    ecs_vec_fini_t(NULL, ctx, ecs_entity_t);
    ecs_os_free(ctx);
}

void box_portal_sensors_import(
    ecs_world_t *world)
{
    ecs_vec_t *changed = ecs_os_calloc_t(ecs_vec_t);

    ecs_vec_init_t(NULL, changed, ecs_entity_t, 0);
    ecs_add_pair(world, ecs_id(PortalSensor), EcsWith, ecs_id(PhysicsTrigger));
    ecs_add_pair(world, PortalActor, EcsWith, ecs_id(PhysicsVisitor));

    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "Sensors" }),
        .phase = EcsPreUpdate,
        .query.terms = {
            { .id = ecs_id(PortalSensor), .inout = EcsInOut },
            { .id = ecs_id(PhysicsTrigger), .inout = EcsInOut }
        },
        .run = BoxPortalSensors,
        .immediate = true,
        .ctx = changed,
        .ctx_free = box_portal_sensors_free
    });
}
