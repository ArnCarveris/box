/**
 * @file render/shadow_atlas.c
 * @brief Tile allocation of the shadow atlases and the projections of spot and point light tiles.
 *
 * Lights get power of two tiles nearest first; the tiles are placed by size and entity in
 * quadtree order, so where a tile lies depends only on the set of lights and their sizes. Spot
 * and point lights share the allocation, one tile each.
 */

#include "lights.h"
#include "packet_light.h"
#include "shadows.h"
#include <math.h>
#include <stdlib.h>

/** Edge of a shadow atlas without ShadowAtlas */
#define BOX_SHADOW_ATLAS_DEFAULT (2048)

/** Smallest tile of a shadow atlas without ShadowAtlas */
#define BOX_SHADOW_ATLAS_MIN_TILE (64)

/** Smallest projected size in texels of a caster of a tile without ShadowAtlas */
#define BOX_SHADOW_ATLAS_MIN_CASTER (4.0f)

/** Above this vertical component a spot light tile takes +Z as its up axis */
#define BOX_SHADOW_SPOT_POLE (0.99f)

/** Tangent of the half field of view of an octant of a point light tile, sqrt(6) */
#define BOX_SHADOW_OCTAHEDRAL_TANGENT (2.4494897427831781f)

/** Nearest an opening may be to a light along its normal to get a tile through it */
#define BOX_SHADOW_OPENING_NEAR (0.02f)

/** Distance before the opening from which such a tile holds casters, for a light far away */
#define BOX_SHADOW_OPENING_DEPTH (200.0f)

/** Room of such a tile around its opening, so that its frame lies in it */
#define BOX_SHADOW_OPENING_AROUND (0.05f)

/** Round a value down to a power of two.
 *
 * @param value The value
 * @return The largest power of two not above value, 0 for a value below 1
 */
static int32_t box_shadow_pow2(
    int32_t value)
{
    int32_t result = 0;
    if (value >= 1) {
        result = 1;
        while (result <= value / 2) {
            result <<= 1;
        }
    }

    return result;
}

void box_render_shadow_atlas_settings(
    const ShadowAtlas *in,
    ShadowAtlas *out)
{
    ShadowAtlas value = in ? *in : (ShadowAtlas){
        .resolution = BOX_SHADOW_ATLAS_DEFAULT,
        .min_tile = BOX_SHADOW_ATLAS_MIN_TILE,
        .min_caster_texels = BOX_SHADOW_ATLAS_MIN_CASTER
    };
    out->resolution = box_shadow_pow2(box_clampi(value.resolution,
        BOX_RENDER_SHADOW_ATLAS_MIN, BOX_RENDER_SHADOW_ATLAS_MAX));
    out->min_tile = box_shadow_pow2(box_clampi(value.min_tile, 1, out->resolution));
    out->min_caster_texels = value.min_caster_texels > 0.0f ? value.min_caster_texels : 0.0f;
}

int32_t box_render_shadow_request_size(
    int32_t resolution,
    const ShadowAtlas *atlas)
{
    return box_clampi(box_shadow_pow2(resolution), atlas->min_tile, atlas->resolution);
}

/** Order two requests by priority: nearer, then larger, then the lower entity, then the earlier
 * request.
 *
 * @param pa The first box_render_shadow_order_t
 * @param pb The second box_render_shadow_order_t
 * @return Negative when the first comes first, positive when the second does
 */
static int box_shadow_priority_compare(
    const void *pa,
    const void *pb)
{
    const box_render_shadow_order_t *a = pa, *b = pb;
    int result;
    if (a->distance != b->distance) {
        result = a->distance < b->distance ? -1 : 1;
    } else if (a->size != b->size) {
        result = a->size > b->size ? -1 : 1;
    } else if (a->light != b->light) {
        result = a->light < b->light ? -1 : 1;
    } else {
        result = a->index < b->index ? -1 : (a->index > b->index);
    }

    return result;
}

/** Order two allocated tiles by placement: larger, then of the lower entity, then the earlier
 * request.
 *
 * @param pa The first box_render_shadow_order_t, its size the allocated edge
 * @param pb The second box_render_shadow_order_t, its size the allocated edge
 * @return Negative when the first is placed first, positive when the second is
 */
static int box_shadow_placement_compare(
    const void *pa,
    const void *pb)
{
    const box_render_shadow_order_t *a = pa, *b = pb;
    int result;
    if (a->size != b->size) {
        result = a->size > b->size ? -1 : 1;
    } else if (a->light != b->light) {
        result = a->light < b->light ? -1 : 1;
    } else {
        result = a->index < b->index ? -1 : (a->index > b->index);
    }

    return result;
}

/** Get the coordinate in the even bits of a Morton index.
 *
 * @param index The index
 * @return The coordinate
 */
static int32_t box_shadow_morton(
    int64_t index)
{
    int32_t result = 0, bit;
    for (bit = 0; bit < 31; bit ++) {
        result |= (int32_t)((index >> (2 * bit)) & 1) << bit;
    }

    return result;
}

int32_t box_render_shadow_allocate(
    const box_render_shadow_request_t *requests,
    int32_t count,
    const ShadowAtlas *atlas,
    box_render_shadow_place_t *out,
    int32_t *dropped,
    ecs_vec_t *scratch)
{
    ecs_vec_t local;
    ecs_vec_init_t(NULL, &local, box_render_shadow_order_t, 0);
    ecs_vec_t *vec = scratch ? scratch : &local;
    int64_t left = (int64_t)atlas->resolution * atlas->resolution, cursor = 0;
    int32_t i, tiles = 0, warped = 0, lost = 0, min_tile = glm_max(atlas->min_tile, 1);
    ecs_vec_set_count_t(NULL, vec, box_render_shadow_order_t, count);
    box_render_shadow_order_t *order = ecs_vec_first(vec);
    for (i = 0; i < count; i ++) {
        out[i] = (box_render_shadow_place_t){0};
        order[i] = (box_render_shadow_order_t){
            .light = requests[i].light,
            .distance = requests[i].distance,
            .size = requests[i].size,
            .index = i
        };
    }

    if (count > 1) {
        qsort(order, (size_t)count, sizeof(box_render_shadow_order_t),
            box_shadow_priority_compare);
    }

    for (i = 0; i < count; i ++) {
        int32_t size = box_shadow_pow2(glm_min(glm_max(order[i].size, min_tile),
            atlas->resolution));
        while (size >= min_tile && (int64_t)size * size > left) {
            size >>= 1;
        }

        int32_t warp = requests[order[i].index].warped;
        if (tiles + warped + warp >= BOX_RENDER_SHADOW_TILES || size < min_tile ||
            warped + warp > BOX_RENDER_SHADOW_WARPED)
        {
            lost ++;
            continue;
        }

        warped += warp;
        out[order[i].index].size = size;
        left -= (int64_t)size * size;
        order[tiles] = order[i];
        order[tiles].size = size;
        tiles ++;
    }

    if (tiles > 1) {
        qsort(order, (size_t)tiles, sizeof(box_render_shadow_order_t),
            box_shadow_placement_compare);
    }

    for (i = 0; i < tiles; i ++) {
        box_render_shadow_place_t *place = &out[order[i].index];
        int64_t area = (int64_t)place->size * place->size;
        int64_t cell = cursor / area;
        place->x = box_shadow_morton(cell) * place->size;
        place->y = box_shadow_morton(cell >> 1) * place->size;
        cursor += area;
    }

    if (dropped) {
        *dropped = lost;
    }

    if (!scratch) {
        ecs_vec_fini_t(NULL, &local, box_render_shadow_order_t);
    }

    return tiles;
}

float box_render_shadow_near(
    float range)
{
    return glm_max(range * BOX_RENDER_SHADOW_NEAR_FRACTION, BOX_RENDER_SHADOW_NEAR_MIN);
}

float box_render_shadow_far(
    float range)
{
    return glm_max(range, box_render_shadow_near(range) * 2.0f);
}

void box_render_shadow_spot(
    const float *position,
    const float *direction,
    float range,
    float outer,
    const box_render_shadow_place_t *place,
    int32_t resolution,
    box_render_shadow_record_t *out)
{
    vec3 forward, right, up, pole = {0, 1, 0};
    float near_ = box_render_shadow_near(range);
    float far_ = box_render_shadow_far(range);
    float size = (float)glm_max(place->size, 1);
    float margin = 0.5f * (float)BOX_RENDER_SHADOW_FILTER_MAX + 1.0f;
    float widen = size > 4.0f * margin ? size / (size - 2.0f * margin) : 2.0f;
    float tangent = tanf(glm_rad(glm_clamp(outer, 0.01f, 89.9f))) * widen;
    float res = (float)glm_max(resolution, 1);
    int32_t i;
    tangent = glm_min(tangent, tanf(glm_rad(BOX_RENDER_SHADOW_SPOT_ANGLE_MAX)));
    glm_vec3_copy(ECS_CONST_CAST(float*, direction), forward);
    if (glm_vec3_norm(forward) < 1e-6f) {
        glm_vec3_copy((vec3){0, 0, 1}, forward);
    }

    glm_vec3_normalize(forward);
    if (fabsf(forward[1]) > BOX_SHADOW_SPOT_POLE) {
        glm_vec3_copy((vec3){0, 0, 1}, pole);
    }

    glm_vec3_crossn(forward, pole, right);
    glm_vec3_cross(right, forward, up);
    float px = glm_vec3_dot(right, ECS_CONST_CAST(float*, position));
    float py = glm_vec3_dot(up, ECS_CONST_CAST(float*, position));
    float pz = glm_vec3_dot(forward, ECS_CONST_CAST(float*, position));
    float depth = near_ / (far_ - near_);
    glm_mat4_zero(out->matrix);
    for (i = 0; i < 3; i ++) {
        out->matrix[i][0] = right[i] / tangent;
        out->matrix[i][1] = up[i] / tangent;
        out->matrix[i][2] = -forward[i] * depth;
        out->matrix[i][3] = forward[i];
    }

    out->matrix[3][0] = -px / tangent;
    out->matrix[3][1] = -py / tangent;
    out->matrix[3][2] = (far_ + pz) * depth;
    out->matrix[3][3] = -pz;
    out->rect[0] = (float)place->x / res;
    out->rect[1] = (float)place->y / res;
    out->rect[2] = size / res;
    out->rect[3] = 1.0f / res;
    out->params[0] = near_;
    out->params[1] = far_;
    out->params[2] = 2.0f * tangent / size;
    out->params[3] = size;
    for (i = 0; i < 3; i ++) {
        out->light[i] = position[i];
    }

    out->light[3] = (float)BOX_RENDER_SHADOW_PERSPECTIVE;
}

float box_render_shadow_opening(
    const float *position,
    const box_render_portal_opening_t *opening,
    float range,
    const box_render_shadow_place_t *place,
    int32_t resolution,
    box_render_shadow_record_t *out)
{
    float near_ = box_render_shadow_near(range), far_ = box_render_shadow_far(range), depth;
    float size = (float)glm_max(place->size, 1);
    float margin = 0.5f * (float)BOX_RENDER_SHADOW_FILTER_MAX + 1.0f;
    float widen = size > 4.0f * margin ? size / (size - 2.0f * margin) : 2.0f;
    float res = (float)glm_max(resolution, 1), result;
    vec3 axes[3], to;
    float slope[2], half[2], widest = 0;
    int32_t i, k;

    glm_vec3_normalize_to(ECS_CONST_CAST(float*, opening->right), axes[0]);
    glm_vec3_normalize_to(ECS_CONST_CAST(float*, opening->up), axes[1]);
    glm_vec3_cross(axes[1], axes[0], axes[2]);
    glm_vec3_sub(ECS_CONST_CAST(float*, opening->center), ECS_CONST_CAST(float*, position), to);
    result = glm_vec3_dot(to, axes[2]);
    if (result < 0) {
        glm_vec3_negate(axes[0]);
        glm_vec3_negate(axes[2]);
        result = -result;
    }

    if (result < glm_max(BOX_SHADOW_OPENING_NEAR, 2.0f * near_) || result >= far_) {
        result = 0;
        goto done;
    }

    near_ = glm_max(near_, result - BOX_SHADOW_OPENING_DEPTH);
    depth = near_ / (far_ - near_);
    half[0] = glm_vec3_norm(ECS_CONST_CAST(float*, opening->right));
    half[1] = glm_vec3_norm(ECS_CONST_CAST(float*, opening->up));
    glm_mat4_zero(out->matrix);
    for (k = 0; k < 2; k ++) {
        float tangent = (half[k] + BOX_SHADOW_OPENING_AROUND) / result * widen;
        slope[k] = glm_vec3_dot(to, axes[k]) / result;
        widest = glm_max(widest, tangent);
        for (i = 0; i < 3; i ++) {
            out->matrix[i][k] = (axes[k][i] - slope[k] * axes[2][i]) / tangent;
        }
    }

    for (i = 0; i < 3; i ++) {
        out->matrix[i][2] = -axes[2][i] * depth;
        out->matrix[i][3] = axes[2][i];
        out->light[i] = position[i];
    }

    for (k = 0; k < 4; k ++) {
        out->matrix[3][k] = k == 2 ? far_ * depth : 0;
        for (i = 0; i < 3; i ++) {
            out->matrix[3][k] -= out->matrix[i][k] * position[i];
        }
    }

    out->rect[0] = (float)place->x / res;
    out->rect[1] = (float)place->y / res;
    out->rect[2] = size / res;
    out->rect[3] = 1.0f / res;
    out->params[0] = near_;
    out->params[1] = far_;
    out->params[2] = 2.0f * widest / size;
    out->params[3] = size;
    out->light[3] = (float)BOX_RENDER_SHADOW_PERSPECTIVE;

done:
    return result;
}

void box_render_shadow_side(
    const box_render_shadow_record_t *record,
    float distance,
    const box_render_portal_opening_t *opening,
    box_render_shadow_side_t side,
    box_render_shadow_tile_t *tile)
{
    bool before = side == BOX_RENDER_SHADOW_BEFORE;
    float near_ = before ? record->params[0] : distance;
    float far_ = before ? distance : record->params[1];
    float depth = near_ / (far_ - near_);
    int32_t i;

    glm_mat4_copy(ECS_CONST_CAST(vec4*, record->matrix), tile->matrix);
    for (i = 0; i < 4; i ++) {
        tile->matrix[i][2] = (i == 3 ? far_ * depth : 0) - tile->matrix[i][3] * depth;
    }

    if (before) {
        glm_mat4_mul(tile->matrix, ECS_CONST_CAST(vec4*, opening->warp), tile->matrix);
    }

    tile->side = side;
    tile->split = record->params[0] * (record->params[1] - distance) /
        (distance * (record->params[1] - record->params[0]));
}

void box_render_shadow_point(
    const float *position,
    float range,
    const box_render_shadow_place_t *place,
    int32_t resolution,
    box_render_shadow_record_t *out)
{
    float size = (float)glm_max(place->size, 1);
    float res = (float)glm_max(resolution, 1);
    int32_t i;
    glm_mat4_zero(out->matrix);
    out->rect[0] = (float)place->x / res;
    out->rect[1] = (float)place->y / res;
    out->rect[2] = size / res;
    out->rect[3] = 1.0f / res;
    out->params[0] = box_render_shadow_near(range);
    out->params[1] = box_render_shadow_far(range);
    out->params[2] = 2.0f * BOX_SHADOW_OCTAHEDRAL_TANGENT / size;
    out->params[3] = size;
    for (i = 0; i < 3; i ++) {
        out->light[i] = position[i];
    }

    out->light[3] = (float)BOX_RENDER_SHADOW_OCTAHEDRAL;
}

void box_render_shadow_point_planes(
    const box_render_shadow_tile_t *tile,
    vec4 *out)
{
    int32_t i;
    for (i = 0; i < 6; i ++) {
        float sign = (i & 1) ? -1.0f : 1.0f;
        glm_vec4_zero(out[i]);
        out[i][i / 2] = sign;
        out[i][3] = tile->far_ - sign * tile->position[i / 2];
    }
}

void box_render_shadow_octant_planes(
    const box_render_shadow_tile_t *tile,
    int32_t octant,
    vec4 *out)
{
    int32_t i;
    box_render_shadow_point_planes(tile, out);
    for (i = 0; i < 3; i ++) {
        int32_t negative = (octant >> i) & 1;
        float sign = negative ? -1.0f : 1.0f;
        out[i * 2 + negative][3] = -sign * tile->position[i];
    }
}

/** Get the bounds of what the tile of one side of a warp holds: the box around its frustum.
 *
 * @param tile The tile
 * @param min Receives the smallest corner
 * @param max Receives the largest corner
 */
static void box_shadow_side_bounds(
    const box_render_shadow_tile_t *tile,
    float *min,
    float *max)
{
    mat4 inverse;
    int32_t i;

    glm_mat4_inv(ECS_CONST_CAST(vec4*, tile->matrix), inverse);
    glm_vec3_fill(min, FLT_MAX);
    glm_vec3_fill(max, -FLT_MAX);
    for (i = 0; i < 8; i ++) {
        vec4 corner = { i & 1 ? 1 : -1, i & 2 ? 1 : -1, i & 4 ? 1 : 0, 1 };

        glm_mat4_mulv(inverse, corner, corner);
        glm_vec3_scale(corner, 1.0f / corner[3], corner);
        glm_vec3_minv(min, corner, min);
        glm_vec3_maxv(max, corner, max);
    }
}

void box_render_shadow_tile_bounds(
    const box_render_shadow_tile_t *tile,
    float *min,
    float *max)
{
    float far_ = glm_max(tile->far_, 0.0f);
    int32_t i;
    for (i = 0; i < 3; i ++) {
        min[i] = tile->position[i] - far_;
        max[i] = tile->position[i] + far_;
    }

    if (tile->side) {
        box_shadow_side_bounds(tile, min, max);
        goto done;
    }

    if (tile->projection == BOX_RENDER_SHADOW_OCTAHEDRAL) {
        goto done;
    }

    vec3 forward, right;
    for (i = 0; i < 3; i ++) {
        forward[i] = tile->matrix[i][3];
        right[i] = tile->matrix[i][0];
    }

    float scale = glm_vec3_norm(right);
    if (scale < 1e-6f || glm_vec3_norm(forward) < 1e-6f) {
        goto done;
    }

    glm_vec3_normalize(forward);
    float radius = far_ * GLM_SQRT2f / scale;
    for (i = 0; i < 3; i ++) {
        float center = tile->position[i] + forward[i] * far_;
        float extent = radius * sqrtf(glm_max(1.0f - forward[i] * forward[i], 0.0f));
        float lo = glm_min(tile->position[i], center - extent);
        float hi = glm_max(tile->position[i], center + extent);
        min[i] = glm_max(min[i], lo);
        max[i] = glm_min(max[i], hi);
    }

done:
    return;
}

/** Check whether a box reaches into what a shadow atlas tile holds, given the bounds of the tile.
 *
 * @param tile The tile
 * @param lo Minimum corner of the tile bounds, see box_render_shadow_tile_bounds
 * @param hi Maximum corner of the tile bounds
 * @param min Minimum corner of the box
 * @param max Maximum corner of the box
 * @return Whether a caster in the box may change the tile
 */
static bool box_shadow_tile_reaches(
    const box_render_shadow_tile_t *tile,
    const float *lo,
    const float *hi,
    const float *min,
    const float *max)
{
    bool result = true;
    int32_t i;
    if (tile->projection == BOX_RENDER_SHADOW_OCTAHEDRAL) {
        float far_ = glm_max(tile->far_, 0.0f), distance = 0.0f;
        for (i = 0; i < 3; i ++) {
            float d = glm_max(glm_max(min[i] - tile->position[i],
                tile->position[i] - max[i]), 0.0f);
            distance += d * d;
        }

        result = distance <= far_ * far_;
    } else {
        for (i = 0; i < 3 && result; i ++) {
            result = min[i] <= hi[i] && max[i] >= lo[i];
        }
    }

    return result;
}

bool box_render_shadow_tile_touches(
    const box_render_shadow_tile_t *tile,
    const float *min,
    const float *max)
{
    vec3 lo, hi;
    box_render_shadow_tile_bounds(tile, lo, hi);

    return box_shadow_tile_reaches(tile, lo, hi, min, max);
}

void box_render_shadow_touched(
    box_render_shadow_tile_t *tiles,
    int32_t count,
    ecs_entity_t scene,
    const box_render_shadow_region_t *regions,
    int32_t region_count)
{
    vec3 lo[BOX_RENDER_SHADOW_TILES], hi[BOX_RENDER_SHADOW_TILES];
    int32_t i, j, left = 0;
    ecs_assert(count <= BOX_RENDER_SHADOW_TILES, ECS_INVALID_PARAMETER, NULL);
    for (j = 0; j < count; j ++) {
        left += !tiles[j].render;
        box_render_shadow_tile_bounds(&tiles[j], lo[j], hi[j]);
    }

    for (i = 0; left && i < region_count; i ++) {
        if (regions[i].scene != scene) {
            continue;
        }

        for (j = 0; j < count; j ++) {
            if (!tiles[j].render && box_shadow_tile_reaches(&tiles[j], lo[j], hi[j],
                regions[i].min, regions[i].max))
            {
                tiles[j].render = true;
                left --;
            }
        }
    }
}

/** Prepare the empty shadow atlas state of a scene.
 *
 * @param s The scene
 */
void box_lights_atlas_init(
    box_light_scene_t *s)
{
    ecs_vec_init_t(NULL, &s->casters, box_light_caster_t, 0);
    ecs_vec_init_t(NULL, &s->suns, box_light_sun_t, 0);
    ecs_vec_init_t(NULL, &s->atlas.records, box_render_shadow_record_t, 0);
    ecs_vec_init_t(NULL, &s->atlas.tiles, box_render_shadow_tile_t, 0);
    ecs_vec_init_t(NULL, &s->atlas.sent, box_render_shadow_record_t, 0);
    ecs_vec_init_t(NULL, &s->atlas.known, box_light_tile_t, 0);
}

/** Free the shadow atlas state of a scene; its atlas is released by the caller.
 *
 * @param s The scene
 */
void box_lights_atlas_fini(
    box_light_scene_t *s)
{
    ecs_vec_fini_t(NULL, &s->casters, box_light_caster_t);
    ecs_vec_fini_t(NULL, &s->suns, box_light_sun_t);
    ecs_vec_fini_t(NULL, &s->atlas.records, box_render_shadow_record_t);
    ecs_vec_fini_t(NULL, &s->atlas.tiles, box_render_shadow_tile_t);
    ecs_vec_fini_t(NULL, &s->atlas.sent, box_render_shadow_record_t);
    ecs_vec_fini_t(NULL, &s->atlas.known, box_light_tile_t);
}

/** Destroy the shadow atlas of a scene and its tile buffer when it has them.
 *
 * @param l The state
 * @param s The scene
 * @param p The packet, receives the destroys
 */
void box_lights_atlas_release(
    box_render_lights_t *l,
    box_light_scene_t *s,
    box_render_packet_t *p)
{
    box_light_atlas_t *a = &s->atlas;
    if (!a->handle) {
        goto done;
    }

    if (a->resolution) {
        box_render_packet_resource(p, BOX_RENDER_SHADOW_ATLAS, BOX_RENDER_DESTROY, a->handle, 0);
    }

    if (a->buffer) {
        box_render_packet_resource(p, BOX_RENDER_BUFFER, BOX_RENDER_DESTROY, a->handle, 0);
    }

    box_render_handles_release(&l->atlas_handles, a->handle);
    a->handle = 0;
    a->resolution = 0;
    a->buffer = false;
    ecs_vec_clear(&a->sent);
    ecs_vec_clear(&a->known);
done:
    return;
}

/** Give every scene with lights its ShadowAtlas, the first one of a scene that has several, or
 * the defaults.
 *
 * @param world The world
 * @param l The state
 */
static void box_lights_collect_atlases(
    ecs_world_t *world,
    box_render_lights_t *l)
{
    int32_t i;
    ecs_iter_t it = ecs_query_iter(world, l->atlases);
    while (ecs_query_next(&it)) {
        const ShadowAtlas *values = ecs_field(&it, ShadowAtlas, 0);
        for (i = 0; i < it.count; i ++) {
            int32_t index = box_lights_find(l, box_view_scene_field(&it, 1, i));
            box_light_scene_t *s = index != -1
                ? ecs_vec_get_t(&l->scenes, box_light_scene_t, index)
                : NULL;
            if (s && !s->atlas.found) {
                s->atlas.found = true;
                box_render_shadow_atlas_settings(&values[i], &s->atlas.settings);
            }
        }
    }

    for (i = 0; i < ecs_vec_count(&l->scenes); i ++) {
        box_light_scene_t *s = ecs_vec_get_t(&l->scenes, box_light_scene_t, i);
        if (!s->atlas.found) {
            box_render_shadow_atlas_settings(NULL, &s->atlas.settings);
        }
    }
}

/** Check whether a view of the packet renders the shadows of the spot and point lights of a
 * scene: it is lit by the lights of the scene, renders shadows, has
 * LightSettings.punctual_shadows and its camera has a depth range.
 *
 * @param v The view
 * @param scene The scene of the lights
 * @return Whether the view samples the shadow atlas of the scene
 */
static bool box_lights_shadow_view(
    const box_render_view_t *v,
    ecs_entity_t scene)
{
    return v->view && v->light_settings.enabled && v->shadow_settings.enabled &&
        v->light_settings.scene == scene &&
        (v->features & BOX_RENDER_FEATURE_PUNCTUAL_SHADOWS) &&
        box_camera_has_depth(&v->camera_data);
}

/** Check whether a tile must render because it or its light changed since the last frame: it
 * is new, moved, resized, or its record, kind or shadow_resolution differ.
 *
 * @param a The atlas, whose known tiles are those of the last frame
 * @param caster The light of the tile
 * @param record The record of the tile in this frame
 * @return Whether the tile renders
 */
static bool box_lights_tile_changed(
    const box_light_atlas_t *a,
    const box_light_caster_t *caster,
    const box_render_shadow_record_t *record)
{
    bool result = true;
    int32_t i;
    for (i = 0; i < ecs_vec_count(&a->known); i ++) {
        const box_light_tile_t *k = ecs_vec_get_t(&a->known, box_light_tile_t, i);
        if (k->light == caster->entity && k->via == caster->via) {
            result = k->point != caster->point || k->resolution != caster->resolution ||
                ecs_os_memcmp_t(&k->record, record, box_render_shadow_record_t);
            break;
        }
    }

    return result;
}

/** Set the two tiles of a light taken through a warp: the one of its record holds the casters of
 * the lamp's side, and one added to l->beyond those beyond.
 *
 * shortcut: a light too close to the plane of the opening gets no tile and throws no shadow, aim
 * the tile at the light's cone when lamps in a doorway need one.
 *
 * @param l The state
 * @param light The light
 * @param caster Its caster
 * @param place Its place
 * @param resolution Edge of the atlas in texels
 * @param record Receives the record
 * @param tile The tile of the record, updated
 * @return Whether the light has a tile
 */
static bool box_lights_shadow_warped(
    box_render_lights_t *l,
    const box_render_light_t *light,
    const box_light_caster_t *caster,
    const box_render_shadow_place_t *place,
    int32_t resolution,
    box_render_shadow_record_t *record,
    box_render_shadow_tile_t *tile)
{
    box_render_portal_opening_t opening;
    float distance;

    box_render_portal_lights_opening(l->portals, caster->via, &opening);
    distance = box_render_shadow_opening(light->position, &opening, caster->range, place,
        resolution, record);
    if (distance > 0) {
        box_render_shadow_tile_t *other = ecs_vec_append_t(NULL, &l->beyond,
            box_render_shadow_tile_t);

        *other = *tile;
        box_render_shadow_side(record, distance, &opening, BOX_RENDER_SHADOW_BEFORE, tile);
        box_render_shadow_side(record, distance, &opening, BOX_RENDER_SHADOW_BEYOND, other);
        glm_mat4_inv(opening.warp, opening.warp);
        glm_mat4_mulv3(opening.warp, ECS_CONST_CAST(float*, light->position), 1, tile->position);
    }

    return distance > 0;
}

/** Get how far the views with shadows are from the opening the sun shines out of, which ranks its
 * tile, as the sun itself has no place.
 *
 * @param l The state, whose views are set
 * @param p The packet
 * @param via The via of the sun
 * @return The distance of the nearest
 */
static float box_lights_sun_distance(
    const box_render_lights_t *l,
    const box_render_packet_t *p,
    uint32_t via)
{
    box_render_portal_opening_t opening;
    float result = FLT_MAX;
    int32_t i;

    box_render_portal_lights_opening(l->portals, via, &opening);
    for (i = 0; i < ecs_vec_count(&l->views); i ++) {
        const box_render_view_t *v = ecs_vec_get_t(&p->views, box_render_view_t,
            *ecs_vec_get_t(&l->views, int32_t, i));
        result = glm_min(result, glm_vec3_distance(box_render_view_cull_transform(v)[3],
            opening.center));
    }

    return result;
}

/** Render both tiles of a light taken through a warp when one renders, since they share a place.
 *
 * @param tiles The tiles, those of the records first
 * @param records Tiles of the records
 * @param count Tiles
 */
static void box_lights_shadow_pair(
    box_render_shadow_tile_t *tiles,
    int32_t records,
    int32_t count)
{
    int32_t i, j;
    for (i = records; i < count; i ++) {
        for (j = 0; j < records; j ++) {
            if (tiles[j].light == tiles[i].light && tiles[j].via == tiles[i].via) {
                tiles[j].render = tiles[i].render = tiles[j].render || tiles[i].render;
            }
        }
    }
}

/** Allocate the tiles of the shadow casting spot and point lights of a scene that a view with
 * shadows sees, write their tile records and give each light its record index; both kinds
 * share the budget and the placement of the atlas.
 *
 * A tile renders when it changed (box_lights_tile_changed), a shadow caster changed within its
 * bounds (box_render_shadow_touched), the atlas is created in this frame or caching is off; the
 * atlas keeps the others. The tiles become the known tiles of the atlas.
 *
 * @param world The world
 * @param l The state
 * @param p The packet
 * @param s The scene
 */
static void box_lights_shadow_tiles(
    ecs_world_t *world,
    box_render_lights_t *l,
    box_render_packet_t *p,
    box_light_scene_t *s)
{
    box_light_atlas_t *a = &s->atlas;
    box_render_light_t *lights = ecs_vec_first_t(
        &s->lists[BOX_LIGHTS_VIEW].lights, box_render_light_t);
    int32_t i, j, n, records, dropped = 0, count = ecs_vec_count(&s->casters);
    bool all = l->uncached || a->resolution != a->settings.resolution ||
        a->min_texels != a->settings.min_caster_texels;
    a->min_texels = a->settings.min_caster_texels;
    ecs_vec_clear(&l->requests);
    ecs_vec_clear(&l->candidates);
    ecs_vec_clear(&l->views);
    ecs_vec_clear(&l->beyond);
    for (i = 0; count && i < ecs_vec_count(&p->views); i ++) {
        if (box_lights_shadow_view(ecs_vec_get_t(&p->views, box_render_view_t, i), s->scene)) {
            *ecs_vec_append_t(NULL, &l->views, int32_t) = i;
        }
    }

    for (i = 0; i < count && ecs_vec_count(&l->views); i ++) {
        const box_light_caster_t *caster = ecs_vec_get_t(&s->casters, box_light_caster_t, i);
        const box_render_light_t *light = &lights[caster->index];
        float distance = FLT_MAX;
        bool seen = false;
        for (j = 0; j < ecs_vec_count(&l->views); j ++) {
            const box_render_view_t *v = ecs_vec_get_t(&p->views, box_render_view_t,
                *ecs_vec_get_t(&l->views, int32_t, j));
            float d = glm_vec3_distance(box_render_view_cull_transform(v)[3],
                ECS_CONST_CAST(float*, light->position)) - caster->range;
            distance = glm_min(distance, glm_max(d, 0.0f));
            seen = seen || box_render_view_sees(v, light->position, caster->range);
        }

        if (light->sun) {
            distance = box_lights_sun_distance(l, p, caster->via);
        }

        if (seen) {
            *ecs_vec_append_t(NULL, &l->requests, box_render_shadow_request_t) =
                (box_render_shadow_request_t){
                    .light = caster->entity,
                    .size = box_render_shadow_request_size(caster->resolution, &a->settings),
                    .distance = distance,
                    .warped = caster->via != 0
                };
            *ecs_vec_append_t(NULL, &l->candidates, int32_t) = i;
        }
    }

    n = ecs_vec_count(&l->requests);
    ecs_vec_set_count_t(NULL, &l->places, box_render_shadow_place_t, n);
    if (!n) {
        goto done;
    }

    l->stats.shadow_tiles += box_render_shadow_allocate(ecs_vec_first(&l->requests), n,
        &a->settings, ecs_vec_first(&l->places), &dropped, &l->order);
    l->stats.shadow_dropped += dropped;
    for (i = 0; i < n; i ++) {
        box_render_shadow_place_t *place = ecs_vec_get_t(
            &l->places, box_render_shadow_place_t, i);
        const box_light_caster_t *caster = ecs_vec_get_t(&s->casters, box_light_caster_t,
            *ecs_vec_get_t(&l->candidates, int32_t, i));
        box_render_light_t *light = &lights[caster->index];
        if (!place->size) {
            continue;
        }

        box_render_shadow_record_t *r = ecs_vec_append_t(
            NULL, &a->records, box_render_shadow_record_t);
        box_render_shadow_tile_t *t = ecs_vec_append_t(NULL, &a->tiles, box_render_shadow_tile_t);
        *t = (box_render_shadow_tile_t){
            .light = caster->entity,
            .x = place->x,
            .y = place->y,
            .size = place->size,
            .via = caster->via,
            .projection = caster->point && !caster->via
                ? BOX_RENDER_SHADOW_OCTAHEDRAL
                : BOX_RENDER_SHADOW_PERSPECTIVE,
            .near_ = box_render_shadow_near(caster->range),
            .far_ = box_render_shadow_far(caster->range)
        };
        glm_vec3_copy(light->position, t->position);
        if (caster->via) {
            if (!box_lights_shadow_warped(l, light, caster, place, a->settings.resolution, r, t)) {
                ecs_vec_remove_last(&a->records);
                ecs_vec_remove_last(&a->tiles);
                l->stats.shadow_tiles --;
                place->size = 0;
                continue;
            }
        } else if (caster->point) {
            box_render_shadow_point(light->position, caster->range, place,
                a->settings.resolution, r);
        } else {
            box_render_shadow_spot(light->position, light->direction, caster->range,
                caster->outer, place, a->settings.resolution, r);
        }

        if (!caster->via) {
            glm_mat4_copy(r->matrix, t->matrix);
        }

        t->render = all || box_lights_tile_changed(a, caster, r);
        light->shadow = (uint32_t)ecs_vec_count(&a->records) - 1;
    }

    records = ecs_vec_count(&a->tiles);
    for (i = 0; i < ecs_vec_count(&l->beyond); i ++) {
        *ecs_vec_append_t(NULL, &a->tiles, box_render_shadow_tile_t) =
            *ecs_vec_get_t(&l->beyond, box_render_shadow_tile_t, i);
    }

    if (l->regions) {
        box_render_shadow_touched(ecs_vec_first(&a->tiles), ecs_vec_count(&a->tiles), s->scene,
            ecs_vec_first(l->regions), ecs_vec_count(l->regions));
    }

    box_lights_shadow_pair(ecs_vec_first(&a->tiles), records, ecs_vec_count(&a->tiles));
    for (i = 0, j = 0; i < n; i ++) {
        const box_light_caster_t *caster = ecs_vec_get_t(&s->casters, box_light_caster_t,
            *ecs_vec_get_t(&l->candidates, int32_t, i));
        if (!ecs_vec_get_t(&l->places, box_render_shadow_place_t, i)->size) {
            continue;
        }

        box_light_tile_t *k = j < ecs_vec_count(&a->known)
            ? ecs_vec_get_t(&a->known, box_light_tile_t, j)
            : ecs_vec_append_t(NULL, &a->known, box_light_tile_t);
        k->light = caster->entity;
        k->resolution = caster->resolution;
        k->point = caster->point;
        k->via = caster->via;
        k->record = *ecs_vec_get_t(&a->records, box_render_shadow_record_t, j);
        j ++;
    }

done:
    ecs_vec_set_count_t(NULL, &a->known, box_light_tile_t, ecs_vec_count(&a->records));

    return;
}

/** Give the shadow tiles of a scene in a packet the sectors their lights light, so a tile skips
 * the casters of the sectors its light does not reach.
 *
 * @param l The state
 * @param s The scene
 * @param p The packet
 * @param tiles The tiles of the scene in the packet
 * @param count Tiles
 */
static void box_lights_shadow_lit(
    box_render_lights_t *l,
    const box_light_scene_t *s,
    box_render_packet_t *p,
    box_render_shadow_tile_t *tiles,
    int32_t count)
{
    const box_light_list_t *list = &s->lists[BOX_LIGHTS_VIEW];
    const ecs_entity_t *entities = ecs_vec_first_t(&list->entities, ecs_entity_t);
    const box_render_light_t *all = ecs_vec_first_t(&list->lights, box_render_light_t);
    int32_t i, j, lights = ecs_vec_count(&list->entities);

    for (i = 0; i < count; i ++) {
        j = 0;
        while (j < lights && (entities[j] != tiles[i].light || all[j].via != tiles[i].via)) {
            j ++;
        }

        if (j < lights) {
            box_render_portal_lights_lit(l->portals, s->scene, &all[j], p, &tiles[i]);
        }
    }
}

/** Send the shadow atlas of a scene, its tile records when they changed and its tiles; release
 * it when the scene has no tile.
 *
 * The atlas is created when the scene first gets a tile and again when its resolution changes;
 * the tile buffer always holds BOX_RENDER_SHADOW_TILES records.
 *
 * @param l The state
 * @param s The scene
 * @param p The packet
 */
static void box_lights_atlas_send(
    box_render_lights_t *l,
    box_light_scene_t *s,
    box_render_packet_t *p)
{
    box_light_atlas_t *a = &s->atlas;
    int32_t count = ecs_vec_count(&a->records), tile_count = ecs_vec_count(&a->tiles);
    uint32_t size = (uint32_t)count * (uint32_t)sizeof(box_render_shadow_record_t);
    if (!count) {
        box_lights_atlas_release(l, s, p);
        goto done;
    }

    if (!a->handle) {
        a->handle = box_render_handles_take(&l->atlas_handles);
    }

    if (a->resolution != a->settings.resolution) {
        box_render_shadow_atlas_desc_t *desc = box_render_packet_resource(p,
            BOX_RENDER_SHADOW_ATLAS, BOX_RENDER_CREATE, a->handle,
            sizeof(box_render_shadow_atlas_desc_t));
        desc->resolution = a->settings.resolution;
        a->resolution = a->settings.resolution;
    }

    if (!a->buffer) {
        box_render_buffer_desc_t *desc = box_render_packet_resource(p, BOX_RENDER_BUFFER,
            BOX_RENDER_CREATE, a->handle, sizeof(box_render_buffer_desc_t));
        desc->size = BOX_RENDER_SHADOW_TILES * sizeof(box_render_shadow_record_t);
        desc->usage = BOX_RENDER_BUFFER_UNIFORM;
        a->buffer = true;
        ecs_vec_clear(&a->sent);
    }

    if (count != ecs_vec_count(&a->sent) ||
        ecs_os_memcmp(ecs_vec_first(&a->records), ecs_vec_first(&a->sent), (ecs_size_t)size))
    {
        ecs_os_memcpy(box_render_packet_upload(p, a->handle, 0, size),
            ecs_vec_first(&a->records), (ecs_size_t)size);
        ecs_vec_set_count_t(NULL, &a->sent, box_render_shadow_record_t, count);
        ecs_os_memcpy(ecs_vec_first(&a->sent), ecs_vec_first(&a->records), (ecs_size_t)size);
    }

    box_render_shadow_atlas_t *atlas = ecs_vec_append_t(
        NULL, &p->shadow_atlases, box_render_shadow_atlas_t);
    atlas->scene = s->scene;
    atlas->handle = a->handle;
    atlas->resolution = a->resolution;
    atlas->min_texels = a->settings.min_caster_texels;
    atlas->first = ecs_vec_count(&p->shadow_tiles);
    atlas->count = tile_count;
    box_render_shadow_tile_t *tiles = ecs_vec_grow_t(NULL, &p->shadow_tiles,
        box_render_shadow_tile_t, tile_count);
    ecs_os_memcpy_n(tiles, ecs_vec_first(&a->tiles), box_render_shadow_tile_t, tile_count);
    box_lights_shadow_lit(l, s, p, tiles, tile_count);
done:
    return;
}

/** Allocate the shadow tiles of every scene and send its atlas, before the light buffers are
 * sent, since the lights hold the index of their tile records.
 *
 * Takes the regions of the shadow casters that changed since the last extract, which the packet
 * hands to the cascades, and has the draw extract record them while a scene has a tile the
 * atlas keeps or a view renders shadows.
 *
 * @param world The world
 * @param l The state
 * @param p The packet
 */
void box_lights_shadows(
    ecs_world_t *world,
    box_render_lights_t *l,
    box_render_packet_t *p)
{
    int32_t i;
    bool record = false, tiles;
    l->regions = box_render_draws_shadow_regions(world);
    if (l->regions) {
        box_render_shadow_regions_cancel(l->regions);
    }

    box_lights_collect_atlases(world, l);
    for (i = 0; i < ecs_vec_count(&l->scenes); i ++) {
        box_light_scene_t *s = ecs_vec_get_t(&l->scenes, box_light_scene_t, i);
        box_lights_shadow_tiles(world, l, p, s);
        box_lights_atlas_send(l, s, p);
        record = record || ecs_vec_count(&s->atlas.known) > 0;
    }

    p->shadow_recorded = l->regions != NULL;
    if (l->regions) {
        int32_t count = ecs_vec_count(l->regions);
        if (count) {
            ecs_os_memcpy_n(ecs_vec_grow_t(NULL, &p->shadow_regions,
                box_render_shadow_region_t, count), ecs_vec_first(l->regions),
                box_render_shadow_region_t, count);
        }

        ecs_vec_clear(l->regions);
        l->regions = NULL;
    }

    tiles = record;
    for (i = 0; i < ecs_vec_count(&p->views) && !record; i ++) {
        record = ecs_vec_get_t(&p->views, box_render_view_t, i)->shadow_settings.enabled;
    }

    box_render_draws_shadow_record(world, record, tiles);
}
