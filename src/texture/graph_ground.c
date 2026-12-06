/**
 * @file texture/graph_ground.c
 * @brief The TexFootprint node kind of texture graphs: the objects that stand on the ground,
 * and the TexWindShadow node kind: where wind drops sand around obstacles.
 */

#include "texture.h"

/** Whether a shape of a TexFootprint is within its range of an area.
 *
 * @param fp The TexFootprint
 * @param s The shape
 * @param area World x and z of the least and the greatest corner of the area
 * @return Whether it is
 */
static bool box_texture_footprint_near(
    const TexFootprint *fp,
    const TexFootprintShape *s,
    const double *area)
{
    double x = fp->x + s->center[0], z = fp->z + s->center[1];
    double dx = glm_max(glm_max(area[0] - x, x - area[2]), 0.0);
    double dz = glm_max(glm_max(area[1] - z, z - area[3]), 0.0);

    return sqrt(dx * dx + dz * dz) - hypot(s->half[0], s->half[1]) <= fp->range;
}

/** Pack the shapes of a TexFootprint: per shape (center, half) and (the angle as a fraction of a
 * turn in bits 0..15, the plateau in 16..23, the kind in 24..25, the profile in 26..27, contact
 * in 28; height, rim, base).
 *
 * With a range and an area only the first max of the shapes within range of the area, which the
 * engine writes widest first.
 *
 * @param node The TexFootprint
 * @param area The area of the graph on DomainWorld, NULL for none
 * @param max Most shapes
 * @param out Receives two vec4 per shape
 * @param count Receives the number of shapes written
 * @return Why a shape is invalid, NULL when they are valid
 */
static char* box_texture_footprint_pack(
    const void *node,
    const double *area,
    int32_t max,
    uint32_t *out,
    int32_t *count)
{
    const TexFootprint *fp = node;
    const TexFootprintShape *shapes = ecs_vec_first(&fp->shapes);
    bool culls = area && fp->range > 0;
    char *result = NULL;
    int32_t i, n = ecs_vec_count(&fp->shapes);
    *count = 0;
    if (n > max && !culls) {
        result = flecs_asprintf("has %d shapes, more than %d", n, max);
    }

    for (i = 0; i < n && !result; i ++) {
        const TexFootprintShape *s = &shapes[i];
        uint32_t *v = &out[*count * 8];
        double turn = fmod((double)s->angle / 360.0, 1.0);
        float plateau = glm_clamp(s->plateau, 0.0f, 1.0f);
        if (!(s->half[0] >= 0) || !(s->half[1] >= 0) || !isfinite(s->half[0]) ||
            !isfinite(s->half[1]) || !isfinite(s->angle))
        {
            result = flecs_asprintf("shape %d has an invalid size or angle", i);
        }

        if (result || *count >= max || (culls && !box_texture_footprint_near(fp, s, area))) {
            continue;
        }

        turn = turn < 0 ? turn + 1.0 : turn;
        ecs_os_memcpy(&v[0], s->center, 2 * ECS_SIZEOF(float));
        ecs_os_memcpy(&v[2], s->half, 2 * ECS_SIZEOF(float));
        v[4] = ((uint32_t)(turn * 65536.0) & 0xffffu) |
            ((uint32_t)(plateau * 255.0f + 0.5f) << 16) |
            (((uint32_t)s->kind & 3u) << 24) |
            (((uint32_t)s->profile & 3u) << 26) |
            ((s->contact ? 1u : 0u) << 28);
        ecs_os_memcpy(&v[5], &s->height, ECS_SIZEOF(float));
        ecs_os_memcpy(&v[6], &s->rim, ECS_SIZEOF(float));
        ecs_os_memcpy(&v[7], &s->base, ECS_SIZEOF(float));
        (*count) ++;
    }

    return result;
}

/** Write the window element of a TexFootprint node: the origin of the window less the origin
 * of the shapes in x and z, subtracted in double precision.
 *
 * @param node The TexFootprint
 * @param origin World x and z of the origin of the window
 * @param out Receives one vec4
 */
static void box_texture_footprint_window(
    const void *node,
    const double origin[2],
    uint32_t *out)
{
    const TexFootprint *fp = node;
    float o[2] = { (float)(origin[0] - fp->x), (float)(origin[1] - fp->z) };
    ecs_os_memcpy(out, o, ECS_SIZEOF(o));
}

/** Get the reach of a TexWindShadow node on DomainWorld: the longer of its walks upwind and
 * downwind, and the texel its bilinear reads span.
 *
 * @param node The TexWindShadow
 * @param texel Meters between neighbouring texels
 * @return Texels
 */
static float box_texture_wind_shadow_reach(
    const void *node,
    float texel)
{
    const TexWindShadow *wind = node;
    float reach = glm_max(wind->reach, wind->windward > 0 ? wind->windward_reach : 0.0f);
    float steps = glm_min(reach / texel, (float)BOX_TEX_WIND_SHADOW_STEPS);

    return steps > 0 ? steps + 2.0f : 0.0f;
}

void box_texture_ground_register(
    ecs_world_t *world)
{
    box_texture_node_register(world, &(box_texture_node_desc_t){
        .component = ecs_id(TexFootprint),
        .output = TexVector,
        .params = {
            { "range", offsetof(TexFootprint, range), ECS_SIZEOF(float), BOX_TEXTURE_PARAM_F32 }
        },
        .array = {
            .name = "shapes",
            .offset = offsetof(TexFootprint, shapes),
            .size = ECS_SIZEOF(TexFootprintShape),
            .max = BOX_TEX_FOOTPRINT_SHAPES,
            .stride = 2,
            .pack = box_texture_footprint_pack,
            .area = true
        },
        .function = "box_tex_footprint",
        .file = "etc/shaders/texture_nodes/footprint.wgsl",
        .window = box_texture_footprint_window,
        .window_size = 1
    });

    box_texture_node_register(world, &(box_texture_node_desc_t){
        .component = ecs_id(TexWindShadow),
        .output = TexScalar,
        .inputs = {
            { "height", offsetof(TexWindShadow, height), TexScalar, "height_value",
                offsetof(TexWindShadow, height_value) },
            { "distance", offsetof(TexWindShadow, distance), TexScalar }
        },
        .params = {
            { "direction", offsetof(TexWindShadow, direction), 8, BOX_TEXTURE_PARAM_F32 },
            { "angle_min", offsetof(TexWindShadow, angle_min), 4, BOX_TEXTURE_PARAM_F32 },
            { "angle_max", offsetof(TexWindShadow, angle_max), 4, BOX_TEXTURE_PARAM_F32 },
            { "length_min", offsetof(TexWindShadow, length_min), 4, BOX_TEXTURE_PARAM_F32 },
            { "length_max", offsetof(TexWindShadow, length_max), 4, BOX_TEXTURE_PARAM_F32 },
            { "taper", offsetof(TexWindShadow, taper), 4, BOX_TEXTURE_PARAM_F32 },
            { "reach", offsetof(TexWindShadow, reach), 4, BOX_TEXTURE_PARAM_F32 },
            { "height_min", offsetof(TexWindShadow, height_min), 4, BOX_TEXTURE_PARAM_F32 },
            { "windward", offsetof(TexWindShadow, windward), 4, BOX_TEXTURE_PARAM_F32 },
            { "windward_reach", offsetof(TexWindShadow, windward_reach), 4,
                BOX_TEXTURE_PARAM_F32 }
        },
        .function = "box_tex_wind_shadow",
        .file = "etc/shaders/texture_nodes/wind_shadow.wgsl",
        .flags = BOX_TEXTURE_NODE_NEIGHBOURHOOD,
        .reach = box_texture_wind_shadow_reach
    });
}
