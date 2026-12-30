/**
 * @file physics/trigger.h
 * @brief Triggers that notice the visitors near them, with sensor shapes of Box3D.
 *
 * A visitor is a small sensor in the space it is in. A trigger is a sensor sphere in each space it
 * is in, so it notices only what is on one of its sides, not what is in a sector that overlaps
 * them. Neither is solid, and queries for what is solid use box_physics_solid_filter.
 */

#ifndef BOX_PHYSICS_TRIGGER_H
#define BOX_PHYSICS_TRIGGER_H

#include "space.h"

/** Sensors of one entity at the most: two sides, of it and of the other entity of a trigger */
#define BOX_PHYSICS_SENSORS (4)

/** The sensor spheres of an entity */
typedef struct box_physics_sensors_t {
    b3BodyId bodies[BOX_PHYSICS_SENSORS]; /**< Their bodies, null for none */
    int32_t spaces[BOX_PHYSICS_SENSORS];  /**< The spaces they are in */
    float radius;          /**< The radius they were made with */
} box_physics_sensors_t;

/** Notices the visitors within a distance */
typedef struct PhysicsTrigger {
    float radius;          /**< The distance, 0 for never */
    ecs_entity_t other;    /**< An entity near which it notices them too, 0 for none */
    box_physics_sensors_t sensors; /**< Its sensors */
} PhysicsTrigger;

/** Is noticed by triggers */
typedef struct PhysicsVisitor {
    box_physics_sensors_t sensors; /**< Its sensor */
} PhysicsVisitor;

extern ECS_COMPONENT_DECLARE(PhysicsTrigger);
extern ECS_COMPONENT_DECLARE(PhysicsVisitor);

/** Get the visitors that a trigger noticed in the last step.
 *
 * @param world The world
 * @param trigger The trigger
 * @param out Receives the entities, one can be there twice
 * @param max Number of entities out has room for
 * @return The number of entities
 */
int32_t box_physics_trigger_visitors(
    const ecs_world_t *world,
    const PhysicsTrigger *trigger,
    ecs_entity_t *out,
    int32_t max);

/** Register the components and the systems that place the sensors before a step.
 *
 * @param world The world
 */
void box_physics_triggers_import(
    ecs_world_t *world);

#endif
