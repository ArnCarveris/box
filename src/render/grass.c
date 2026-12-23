/**
 * @file render/grass.c
 * @brief Extract of the Grass entities: their values with the defaults resolved, their colors
 * linear, their ground relative to the render origin and the Wind of the frame, appended to the
 * packet for the backend, which places and draws their blades in the lit views of their scene
 * (gpu_grass.c).
 */

#include "render.h"
#include "packet_terrain.h"
#include "wind.h"
#include "../grass/grass.h"
#include "../terrain/terrain.h"
#include <math.h>

/** Lowest height of a Terrain whose heights have no range */
#define BOX_RENDER_GRASS_MIN_HEIGHT (-256.0f)

/** Highest height of a Terrain whose heights have no range */
#define BOX_RENDER_GRASS_MAX_HEIGHT (1024.0f)

/** Fill the ground of a Grass on a terrain: the y range of its heights relative to the render
 * origin.
 *
 * @param world The world
 * @param terrain The terrain
 * @param origin Render origin of the frame
 * @param out The grass
 * @return Whether the terrain is a Terrain
 */
static bool box_render_grass_terrain(
    const ecs_world_t *world,
    ecs_entity_t terrain,
    const double *origin,
    box_render_grass_t *out)
{
    const Terrain *t = ecs_is_alive(world, terrain) ? ecs_get(world, terrain, Terrain) : NULL;
    double position[3];
    float low = BOX_RENDER_GRASS_MIN_HEIGHT, high = BOX_RENDER_GRASS_MAX_HEIGHT;
    if (t) {
        box_terrain_position(world, terrain, position);
        if (t->max_height > t->min_height) {
            low = t->min_height;
            high = t->max_height;
        } else if (t->max_height > 0.0f) {
            high = t->max_height;
        }

        out->ground[0] = (float)(position[1] - origin[1]) + low;
        out->ground[1] = (float)(position[1] - origin[1]) + high;
    }

    return t != NULL;
}

void box_render_grass_wind(
    const box_render_wind_t *wind,
    float field[4],
    float strength[4],
    float time[4])
{
    double phase = box_wrap(wind->clock * BOX_RENDER_GRASS_WIND_RATE, 1.0);
    field[0] = wind->direction[0];
    field[1] = wind->direction[1];
    field[2] = wind->offset[0];
    field[3] = wind->offset[1];
    strength[0] = wind->speed;
    strength[1] = wind->gust;
    strength[2] = wind->frequency;
    strength[3] = wind->sway;
    time[0] = (float)phase < 1.0f ? (float)phase : 0.0f;
    time[1] = 0.0f;
    time[2] = 0.0f;
    time[3] = 0.0f;
}

/** Fill the slope and altitude ranges of a Grass.
 *
 * @param g The Grass, resolved
 * @param out The grass
 */
static void box_render_grass_ranges(
    const Grass *g,
    box_render_grass_t *out)
{
    const BiomeRange *ranges[2] = { &g->slope, &g->altitude };
    float *outs[2] = { out->slope, out->altitude };
    int32_t i;
    for (i = 0; i < 2; i ++) {
        const BiomeRange *r = ranges[i];
        bool set = r->min != 0.0f || r->max != 0.0f || r->fade != 0.0f;
        outs[i][0] = r->min;
        outs[i][1] = r->max > r->min ? r->max : r->min;
        outs[i][2] = r->fade > 0.0f ? r->fade : 0.0f;
        outs[i][3] = set ? 1.0f : 0.0f;
    }
}

/** Fill the table of the materials of a Grass on a terrain with a biome: the share of the
 * density and the height of the blades on each slice of the palette of the terrain.
 *
 * @param world The world
 * @param g The Grass, resolved
 * @param out The grass
 */
static void box_render_grass_table(
    const ecs_world_t *world,
    const Grass *g,
    box_render_grass_t *out)
{
    const TerrainPalette *p = ecs_get(world, g->terrain, TerrainPalette);
    int32_t i, s;
    for (i = 0; p && p->layers && i < BOX_GRASS_MATERIALS; i ++) {
        const GrassMaterial *m = &g->materials[i];
        out->materials |= m->material != 0;
        for (s = 0; m->material && s < BOX_TERRAIN_MATERIALS; s ++) {
            if (p->materials[s] == m->material) {
                out->table[s][0] = m->density;
                out->table[s][1] = m->height;
            }
        }
    }
}

/** Append a Grass to the packet.
 *
 * @param world The world
 * @param p The packet
 * @param e The Grass entity
 * @param value The Grass
 */
static void box_render_grass(
    ecs_world_t *world,
    box_render_packet_t *p,
    ecs_entity_t e,
    const Grass *value)
{
    Grass g;
    WorldTransform buf;
    box_render_grass_t out;
    int32_t i;
    box_grass_resolve(value, &g);
    ecs_os_memset_t(&out, 0, box_render_grass_t);
    out.grass = e;
    out.terrain = g.terrain;
    out.scene = box_view_scene_of(world, e);
    if (g.terrain) {
        if (!box_render_grass_terrain(world, g.terrain, p->origin, &out)) {
            goto done;
        }
    } else {
        const WorldTransform *t = box_transform_world(world, e, &buf);
        out.plane = t ? (float)(t->position[1] - p->origin[1]) : (float)-p->origin[1];
        out.ground[0] = out.plane;
        out.ground[1] = out.plane;
    }

    out.field = g.field;
    box_render_grass_ranges(&g, &out);
    if (g.terrain) {
        box_render_grass_table(world, &g, &out);
        if (out.materials && g.field_pixels) {
            int32_t fields = 0;
            for (i = 0; i < ecs_vec_count(&p->grasses); i ++) {
                const box_render_grass_t *prev = ecs_vec_get_t(&p->grasses, box_render_grass_t, i);
                fields += prev->terrain == g.terrain;
            }

            if (fields < BOX_RENDER_GRASS_FAR_MAX) {
                out.field_pixels = g.field_pixels;
            }
        }
    }

    out.density = g.density;
    out.height[0] = g.min_height;
    out.height[1] = g.max_height;
    out.fold = g.fold_height;
    out.width[0] = g.min_width;
    out.width[1] = g.max_width;
    out.base[0] = box_srgb8_to_linear(g.base_color.r);
    out.base[1] = box_srgb8_to_linear(g.base_color.g);
    out.base[2] = box_srgb8_to_linear(g.base_color.b);
    out.tip[0] = box_srgb8_to_linear(g.tip_color.r);
    out.tip[1] = box_srgb8_to_linear(g.tip_color.g);
    out.tip[2] = box_srgb8_to_linear(g.tip_color.b);
    out.clump[0] = g.clump_size;
    out.clump[1] = g.clump_follow;
    out.roughness = g.roughness;
    out.variation = g.variation;
    for (i = 0; i < BOX_GRASS_LODS; i ++) {
        out.lod[i] = g.lod[i];
    }

    out.seed = g.seed;
    out.shadow = g.shadow_distance;
    out.shadow_lights = g.shadow_lights && g.shadow_distance > 0.0f;
    *ecs_vec_append_t(NULL, &p->grasses, box_render_grass_t) = out;
    box_render_packet_use(p, BOX_RENDER_SHADER_GRASS_PLACE);
    box_render_packet_use(p, BOX_RENDER_SHADER_GRASS);
done:
    return;
}

/** Append every Grass to the packet.
 *
 * @param it The iterator of the system
 */
static void BoxRenderExtractGrass(
    ecs_iter_t *it)
{
    const Grass *grass = ecs_field(it, Grass, 0);
    box_render_packet_t *p = box_render_packet(it->world);
    int32_t i;
    for (i = 0; i < it->count; i ++) {
        box_render_grass(it->world, p, it->entities[i], &grass[i]);
    }
}

void box_render_grass_init(
    ecs_world_t *world)
{
    ecs_system(world, {
        .entity = ecs_entity(world, { .name = "extract.Grass" }),
        .phase = RenderExtract,
        .query.terms = {{ .id = ecs_id(Grass), .inout = EcsIn }},
        .callback = BoxRenderExtractGrass
    });
}

void box_render_grass_far(
    const box_render_grass_t *g,
    const box_render_wind_t *wind,
    box_render_grass_far_t *out)
{
    float width = 0.5f * (g->width[0] + g->width[1]);
    float height = 0.5f * (g->height[0] + g->height[1]);
    float cover = 1.0f - expf(-g->density * width * height * BOX_RENDER_GRASS_FAR_AREA);
    float full = g->lod[2] * BOX_RENDER_GRASS_FAR_FULL;
    float start = g->lod[0] > full ? full : g->lod[0];
    cover = cover < BOX_RENDER_GRASS_FAR_COVER_MIN ? BOX_RENDER_GRASS_FAR_COVER_MIN : cover;
    cover = cover > BOX_RENDER_GRASS_FAR_COVER_MAX ? BOX_RENDER_GRASS_FAR_COVER_MAX : cover;
    ecs_os_memset_t(out, 0, box_render_grass_far_t);
    ecs_os_memcpy_n(out->base, g->base, float, 3);
    out->base[3] = g->variation;
    ecs_os_memcpy_n(out->tip, g->tip, float, 3);
    out->tip[3] = cover;
    out->range[0] = start;
    out->range[1] = full;
    out->range[2] = g->lod[2];
    out->range[3] = g->height[1];
    box_render_grass_wind(wind, out->wind_field, out->wind_strength, out->wind_time);
    out->config[0] = g->field >= 0 ? (uint32_t)g->field + 1u : 0u;
    out->config[1] = 1u;
    out->config[2] = g->materials ? 1u : 0u;
    out->config[3] = g->field_pixels;
}

bool box_render_grass_far_of(
    const box_render_packet_t *p,
    uint32_t mesh,
    box_render_grass_far_t *out,
    float shares[BOX_RENDER_GRASS_SLICES])
{
    ecs_entity_t terrain = 0;
    bool result = false;
    int32_t i, s, count = ecs_vec_count(&p->terrain_samples);
    ecs_os_memset_t(out, 0, box_render_grass_far_t);
    ecs_os_memset_n(shares, 0, float, BOX_RENDER_GRASS_SLICES);
    for (i = 0; mesh && i < count && !terrain; i ++) {
        const box_render_terrain_sample_t *s = ecs_vec_get_t(&p->terrain_samples,
            box_render_terrain_sample_t, i);
        terrain = s->mesh == mesh ? s->terrain : 0;
    }

    count = terrain ? ecs_vec_count(&p->grasses) : 0;
    for (i = 0; i < count && !result; i ++) {
        const box_render_grass_t *g = ecs_vec_get_t(&p->grasses, box_render_grass_t, i);
        if (g->terrain == terrain) {
            box_render_grass_far(g, &p->wind, out);
            for (s = 0; g->materials && s < BOX_RENDER_GRASS_SLICES; s ++) {
                shares[s] = g->table[s][0];
            }

            result = true;
        }
    }

    return result;
}

bool box_render_grass_fars_of(
    const box_render_packet_t *p,
    uint32_t mesh,
    box_render_grass_far_t out[BOX_RENDER_GRASS_FAR_MAX],
    uint32_t shares[BOX_RENDER_GRASS_SLICES])
{
    ecs_entity_t terrain = 0;
    int32_t i, s, found = 0, count = ecs_vec_count(&p->terrain_samples);
    ecs_os_memset_n(out, 0, box_render_grass_far_t, BOX_RENDER_GRASS_FAR_MAX);
    ecs_os_memset_n(shares, 0, uint32_t, BOX_RENDER_GRASS_SLICES);
    for (i = 0; mesh && i < count && !terrain; i ++) {
        const box_render_terrain_sample_t *t = ecs_vec_get_t(&p->terrain_samples,
            box_render_terrain_sample_t, i);
        terrain = t->mesh == mesh ? t->terrain : 0;
    }

    count = terrain ? ecs_vec_count(&p->grasses) : 0;
    for (i = 0; i < count && found < BOX_RENDER_GRASS_FAR_MAX; i ++) {
        const box_render_grass_t *g = ecs_vec_get_t(&p->grasses, box_render_grass_t, i);
        if (g->terrain != terrain) {
            continue;
        }

        box_render_grass_far(g, &p->wind, &out[found]);
        for (s = 0; g->materials && s < BOX_RENDER_GRASS_SLICES; s ++) {
            float share = g->table[s][0];
            share = isfinite(share) ? glm_clamp(share, 0.0f, 1.0f) : 0.0f;
            shares[s] |= (uint32_t)lroundf(share * 255.0f) << (8 * found);
        }

        found ++;
    }

    return found > 0;
}

uint32_t box_render_grass_cascades(
    const box_render_grass_t *g,
    const box_render_view_shadows_t *s)
{
    uint32_t result = 0;
    int32_t i, n = s->cascades;
    if (!s->enabled || s->apart || !(g->shadow > 0.0f) || n < 1 ||
        n > BOX_RENDER_SHADOW_CASCADES)
    {
        goto done;
    }

    for (i = 0; i < n; i ++) {
        float start = i ? s->splits[i - 1] : s->near_;
        if (start < g->shadow) {
            result |= 1u << i;
        }
    }

done:
    return result;
}

float box_render_grass_shadow_fade(
    const box_render_grass_t *g)
{
    return g->shadow > 0.0f ? g->shadow * BOX_RENDER_GRASS_SHADOW_FADE : 0.0f;
}

float box_render_grass_shadow_thin(
    const box_render_grass_t *g)
{
    float fade = box_render_grass_shadow_fade(g);

    return fade < g->lod[0] ? fade : g->lod[0];
}

float box_render_grass_shadow_reach(
    const box_render_grass_t *g,
    const float direction[3])
{
    float up = isfinite(direction[1]) ? direction[1] : 1.0f;
    float result = 0.0f;
    if (!(g->shadow > 0.0f)) {
        goto done;
    }

    up = up < BOX_RENDER_GRASS_SHADOW_LOW ? BOX_RENDER_GRASS_SHADOW_LOW : up;
    result = BOX_RENDER_GRASS_SHADOW_SLACK * g->height[1] / up;
    result = result > g->shadow ? g->shadow : result;
done:
    return result;
}
