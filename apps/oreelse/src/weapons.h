/**
 * @file weapons.h
 * @brief The weapons: the astronaut's pistol, the turrets, their projectiles and the import of
 * src/weapons.c, included by game.h.
 */

#ifndef OREELSE_WEAPONS_H
#define OREELSE_WEAPONS_H

/** The projectiles of a run, a singleton run.flecs resets */
ECS_STRUCT(OreArmory, {
    ecs_entity_t root; /**< Parent of the projectiles, an entity of the run, so a restart
                        *   deletes them */
});

/** Seconds between two shots of a weapon at multiplier 1, on a turret prefab (copied) and the
 * astronaut (its pistol). Its OreAttackTimer comes with it.
 */
ECS_STRUCT(OreAttackInterval, {
    float value; /**< Seconds; a turret divides it by its Weapons multiplier */
});

/** Seconds to the next shot of a weapon: it counts down while the weapon has a target, and at 0
 * or below the weapon fires and the interval is added to it
 */
ECS_STRUCT(OreAttackTimer, {
    float value; /**< Seconds */
});

/** Where the shots of a weapon come out and how fast they fly, on a turret prefab (copied) and
 * the astronaut: height above its position and forward along the aim of the turret's head
 */
ECS_STRUCT(OreMuzzle, {
    float speed;   /**< Speed of the projectiles in units per second, 0 for a beam */
    float height;  /**< Height of the muzzle above the weapon's position */
    float forward; /**< Distance of the muzzle ahead of the weapon's center on XZ */
});

/** The projectile a weapon fires, on a turret prefab (copied) and the astronaut */
ECS_STRUCT(OreAmmo, {
    ecs_entity_t projectile; /**< Projectile prefab, Tracer or Missile (etc/projectiles) */
});

/** A weapon that is a continuous beam, on the laser turret's prefab (copied): it deals its damage
 * per second to its target, instantly, and shows the beam from its muzzle to the target
 */
ECS_STRUCT(OreBeam, {
    ecs_entity_t prefab; /**< The beam prefab, LaserBeam: 1 unit long along Z */
});

/** Splash damage of a weapon, on the missile turret's prefab (copied) and its missiles: the
 * explosion deals the full damage to every live critter within radius on XZ
 */
ECS_STRUCT(OreSplash, {
    float radius; /**< Units */
});

/** The launch of a turret's projectile, on the missile turret's prefab: a one shot effect that
 * plays at the muzzle at every shot, turned about Y to the aim of the head (ore_burst_aimed)
 */
ECS_STRUCT(OreLaunchFx, {
    ecs_entity_t burst; /**< The effect template, MissileLaunch, authored along -Z */
});

/** Marks the head of a turret, its part in the prefab that turns about Y to aim */
extern ECS_TAG_DECLARE(OreTurretHead);

/** Marks the muzzle of a turret, the part of its head where the shots and the beam start */
extern ECS_TAG_DECLARE(OreTurretFx);

/** Marks the part of a laser turret that moves to where its beam hits */
extern ECS_TAG_DECLARE(OreTurretHitFx);

/** The state of a turret, on a turret prefab (copied). Its OreTarget comes with it. */
ECS_STRUCT(OreTurret, {
    ecs_entity_t head;   /**< The instance's OreTurretHead, found when it first plays, 0 before */
    ecs_entity_t fx;     /**< The head's OreTurretFx, found with the head: the muzzle, with the
                          *   MuzzleFlash of a gun or missile turret and the BeamGlow of a laser */
    ecs_entity_t hit_fx; /**< The instance's OreTurretHitFx of a laser turret, found with the
                          *   head: it moves to where the beam hits, with the BeamSparks */
    ecs_entity_t beam;   /**< The instance of OreBeam.prefab under the turret that the turret
                          *   moves, shows and hides, created when it first plays, 0 before */
    float aim;           /**< Angle of the head about Y in radians, atan2(dx, dz) of the aim */
});

/** A projectile in flight, on its prefab (copied) with its radius and life: when it is fired its
 * velocity is set. No gravity: it flies straight, or steers when it is homing (OreHoming).
 */
ECS_STRUCT(OreProjectile, {
    float vx;     /**< Velocity along X in units per second */
    float vy;     /**< Velocity along Y */
    float vz;     /**< Velocity along Z */
    float life;   /**< Seconds left, it expires at 0 or below */
    float radius; /**< It hits the nearest live critter within radius on XZ */
});

/** Marks a projectile prefab that homes in on its target (OreTarget, set when it is fired),
 * turning at cfg.missileTurnRate; without a target it takes the nearest live critter within
 * cfg.missileReacquire
 */
extern ECS_TAG_DECLARE(OreHoming);

/** Register the weapons: the astronaut's pistol, the gun, laser and missile turrets, their
 * projectiles and the laser beams.
 *
 * @param world The world
 */
void ore_weapons_import(
    ecs_world_t *world);

#endif
