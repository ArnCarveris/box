/**
 * @file render/skin.c
 * @brief Animation state of the instances of a Skin: the clip and the playback of its Animator
 * in the surface record of an instance, and the clock the vertex stages play it by.
 *
 * A record holds how the clip plays as a function of the game time, or of the time of the world
 * with UnscaledTime, and the clip it fades from after its Animator switched clips, so it is
 * written only when the Animator is set or seeked, not while it plays or fades.
 *
 * An instance with a SkinPose has its bones in its record as well, written when they change.
 */

#include "draw.h"
#include "draw_mover.h"
#include "../animation/skin_pose.h"
#include <math.h>

void box_render_skin_clock(
    double time,
    float out[2])
{
    double t = isfinite(time) && time > 0.0 ? time : 0.0;
    double whole = floor(t / BOX_RENDER_SKIN_CLOCK);
    out[0] = (float)whole;
    out[1] = (float)(t - whole * BOX_RENDER_SKIN_CLOCK);
}

/** Write the SkinPose of an instance into its surface record, and the bounds of both its poses.
 *
 * @param pose The pose
 * @param out The record
 */
static void box_draws_skin_pose(
    const SkinPose *pose,
    box_render_surface_t *out)
{
    out->p[2][3] = 0.0f;
    out->p[3][0] = BOX_RENDER_SKIN_POSED;
    ecs_os_memcpy(&out->p[4], pose->bones, ECS_SIZEOF(pose->bones));
    for (int32_t i = 0; i < 3; i ++) {
        float lo = glm_min(out->p[22][i] - out->p[23][i], pose->min[i]);
        float hi = glm_max(out->p[22][i] + out->p[23][i], pose->max[i]);
        out->p[22][i] = (hi + lo) * 0.5f;
        out->p[23][i] = (hi - lo) * 0.5f;
    }
}

void box_draws_skin(
    const ecs_world_t *world,
    ecs_entity_t e,
    box_render_surface_t *out)
{
    const Skin *skin = ecs_get(world, e, Skin);
    box_animator_playback_t playback = {0};
    int32_t clip = -1, from = -1;
    if (skin && box_animator_playback(world, e, &playback)) {
        clip = box_skin_clip(skin, playback.clip);
        from = skin->fade > 0.0f && playback.from ? box_skin_clip(skin, playback.from) : -1;
    }

    out->p[1][0] = playback.phase;
    out->p[1][1] = playback.rate;
    box_render_skin_clock(playback.unscaled ? ecs_get_world_info(world)->world_time_total :
        box_game_time(world), &out->p[1][2]);
    out->p[2][0] = (float)clip;
    out->p[2][1] = (float)playback.mode;
    out->p[2][2] = playback.unscaled ? 1.0f : 0.0f;
    out->p[2][3] = from >= 0 ? skin->fade : 0.0f;
    out->p[3][0] = (float)from;
    out->p[3][1] = playback.from_time;
    box_render_skin_clock(playback.switched, &out->p[3][2]);
    const SkinPose *pose = ecs_get(world, e, SkinPose);
    if (pose) {
        box_draws_skin_pose(pose, out);
    }
}
