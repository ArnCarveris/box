/**
 * @file particles.h
 * @brief The one shot effects, explosions and combusts and the import of src/particles.c, included
 * by game.h.
 */

#ifndef OREELSE_PARTICLES_H
#define OREELSE_PARTICLES_H

/** The one shot effects the C plays (etc/particles), a singleton oreelse.flecs sets */
ECS_STRUCT(OreEffects, {
    ecs_entity_t foot_dust;   /**< FootDust, at every half step of the astronaut on the ground */
    ecs_entity_t mine_burst;  /**< MineBurst, at every yield of a deposit */
    ecs_entity_t poof_burst;  /**< PoofBurst, where a deposit is used up and a building is placed
                               *   or demolished */
    ecs_entity_t splat_burst; /**< SplatBurst, at the death of the astronaut */
    ecs_entity_t boom_burst;  /**< BoomBurst, the explosion of a missile and of a destroyed
                               *   building (ore_explosion) */
    ecs_entity_t spark_burst; /**< SparkBurst, at the muzzle of a turret that fires, where a
                               *   shot hits a critter or the ground */
    ecs_entity_t hit_puff;    /**< HitPuff, where a shot hits a critter */
    ecs_entity_t impact_dust; /**< ImpactDust, where a shot hits the ground */
});

/** Constants of the explosions and the combusts, a singleton config.flecs sets */
ECS_STRUCT(OreBlastConfig, {
    float explosion_peak;       /**< Peak intensity of the flash of an explosion of scale 1 */
    float explosion_range;      /**< Range of the flash of an explosion of scale 1 */
    float combust_radius_min;   /**< Smallest radius of a combust */
    float combust_radius_max;   /**< Largest radius of a combust */
    float combust_lift;         /**< Times the radius above the critter a combust plays */
    float combust_peak;         /**< Times sqrt(r) the peak intensity of a combust's flash */
    float combust_range;        /**< Range of the flash of a combust of radius 0 */
    float combust_range_radius; /**< Range the flash of a combust gains per unit of radius */
});

/** The flash light of a play of an explosion or a combust, on the root of the instance.
 *
 * ore_explosion and ore_combust set it at every play, and the light of the instance (its child
 * with an EffectFlash and a PointLight) takes the peak and the range of the play.
 */
ECS_STRUCT(OreBlastFlash, {
    float peak;  /**< Intensity the flash starts at, the EffectFlash.intensity of the light, in
                  *   the local units of the light, which the Scale of the play scales */
    float range; /**< Range of the light in its local units */
});

/** Play a one shot effect template at a position, the oreBurst of the original: its sizes,
 * speeds, spawn volumes and layer offsets at scale, unturned.
 *
 * @param world The world, or the stage of a system before EcsPreStore
 * @param effect The effect template (etc/particles), 0 plays nothing
 * @param position World position of the play
 * @param scale Scale of the play, 0 or less for 1
 * @return The root of the instance that plays, 0 when none does
 */
ecs_entity_t ore_burst(
    ecs_world_t *world,
    ecs_entity_t effect,
    const vec3 position,
    float scale);

/** Set the playback state of an emitter that keeps playing (the jet plume, the glints of the
 * Luminite); it is only written when it changes, and an emitter without a ParticlePlayback plays.
 *
 * @param world The world
 * @param stage The stage of the system
 * @param emitter The emitter, 0 for none
 * @param state The playback state
 * @param playing_only Only change an emitter that plays (pause it, leave a stopped one stopped)
 */
void ore_playback_set(
    const ecs_world_t *world,
    ecs_world_t *stage,
    ecs_entity_t emitter,
    PlaybackState state,
    bool playing_only);

/** Play a one shot effect template turned about Y, at its size: the launch of a missile
 * (MissileLaunch, authored along -Z) toward the aim of its turret, as the original's
 * oreLaunchFx turns the velocities and offsets of the bursts.
 *
 * @param world The world, or the stage of a system before EcsPreStore
 * @param effect The effect template
 * @param position World position of the play
 * @param aim Angle about Y in radians the template is turned by
 * @return The root of the instance that plays, 0 when none does
 */
ecs_entity_t ore_burst_aimed(
    ecs_world_t *world,
    ecs_entity_t effect,
    const vec3 position,
    float aim);

/** Play an explosion at a position, the oreExplosion of the original: the effect (BoomBurst)
 * at scale, and its flash light at OreBlastConfig.explosion_peak and
 * OreBlastConfig.explosion_range times the scale.
 *
 * The root scale multiplies light range linearly and intensity quadratically. Dividing the
 * flash peak by scale keeps the resulting peak proportional to scale.
 *
 * @param world The world, or the stage of a system before EcsPreStore
 * @param effect The effect template, BoomBurst
 * @param position World position of the blast
 * @param scale Scale of the blast, 0 or less for 1
 * @return The root of the instance that plays, 0 when none does
 */
ecs_entity_t ore_explosion(
    ecs_world_t *world,
    ecs_entity_t effect,
    const vec3 position,
    float scale);

/** Play the combust of a critter that died, the oreCombust of the original.
 *
 * Clamp r between OreBlastConfig.combust_radius_min and OreBlastConfig.combust_radius_max. Play
 * CombustBurst at OreBlastConfig.combust_lift * r above the position. Scale its sizes, speeds,
 * spawn volumes and offsets by r.
 *
 * Its flash light peaks at OreBlastConfig.combust_peak * sqrt(r) and reaches
 * OreBlastConfig.combust_range + OreBlastConfig.combust_range_radius * r.
 *
 * @param world The world, or the stage of a system before EcsPreStore
 * @param effect The effect template, CombustBurst
 * @param position World position of the critter
 * @param radius Body radius of the critter
 * @return The root of the instance that plays, 0 when none does
 */
ecs_entity_t ore_combust(
    ecs_world_t *world,
    ecs_entity_t effect,
    const vec3 position,
    float radius);

/** Register the particle effects: the flash lights of the explosions and combusts and the
 * script functions oreelse.explosion() and oreelse.combust().
 *
 * @param world The world
 */
void ore_particles_import(
    ecs_world_t *world);

#endif
