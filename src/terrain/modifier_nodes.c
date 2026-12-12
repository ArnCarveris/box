/**
 * @file terrain/modifier_nodes.c
 * @brief The node kinds of texture graphs the height modifiers lower to that read images on the
 * ground: the tiles of the deltas of a sculpt and the image of a stamp.
 */

#include "modifier.h"
#include <math.h>

ECS_COMPONENT_DECLARE(TerrainSculptNode);
ECS_COMPONENT_DECLARE(TerrainStampNode);

/** Write the window element of a sculpt node: the origin of the window in deltas of its image
 * from the first delta of the image, computed in double precision.
 *
 * @param node The TerrainSculptNode
 * @param origin World x and z of the origin of the window
 * @param out Receives one vec4
 */
static void box_terrain_sculpt_node_window(
    const void *node,
    const double origin[2],
    uint32_t *out)
{
    const TerrainSculptNode *n = node;
    double spacing = n->spacing > 0.0f ? (double)n->spacing : 1.0;
    float o[2] = {
        (float)(origin[0] / spacing - (double)n->x * BOX_TERRAIN_SCULPT_TEXELS),
        (float)(origin[1] / spacing - (double)n->z * BOX_TERRAIN_SCULPT_TEXELS)
    };
    ecs_os_memcpy(out, o, ECS_SIZEOF(o));
}

/** Write the window element of a stamp node: the uv of the origin of the window, computed in
 * double precision.
 *
 * @param node The TerrainStampNode
 * @param origin World x and z of the origin of the window
 * @param out Receives one vec4
 */
static void box_terrain_stamp_node_window(
    const void *node,
    const double origin[2],
    uint32_t *out)
{
    const TerrainStampNode *n = node;
    double dx = origin[0] - n->x, dz = origin[1] - n->z;
    float uv[2] = {
        (float)((double)n->axes[0] * dx + (double)n->axes[1] * dz + 0.5),
        (float)((double)n->axes[2] * dx + (double)n->axes[3] * dz + 0.5)
    };
    ecs_os_memcpy(out, uv, ECS_SIZEOF(uv));
}

void box_terrain_nodes_import(
    ecs_world_t *world)
{
    ECS_COMPONENT_DEFINE(world, TerrainSculptNode);
    ECS_COMPONENT_DEFINE(world, TerrainStampNode);
}

void box_terrain_node_kinds(
    ecs_world_t *world)
{
    box_texture_node_register(world, &(box_texture_node_desc_t){
        .component = ecs_id(TerrainSculptNode),
        .output = TexScalar,
        .params = {
            { "spacing", offsetof(TerrainSculptNode, spacing), 4, BOX_TEXTURE_PARAM_F32 },
            { "range", offsetof(TerrainSculptNode, range), 4, BOX_TEXTURE_PARAM_F32 },
            { "serial", offsetof(TerrainSculptNode, serial), 4, BOX_TEXTURE_PARAM_I32 }
        },
        .function = "box_terrain_sculpt",
        .file = "etc/shaders/texture_nodes/terrain_sculpt.wgsl",
        .texture = "texture",
        .texture_offset = offsetof(TerrainSculptNode, texture),
        .linear = "linear",
        .linear_offset = offsetof(TerrainSculptNode, linear),
        .window = box_terrain_sculpt_node_window,
        .window_size = 1
    });

    box_texture_node_register(world, &(box_texture_node_desc_t){
        .component = ecs_id(TerrainStampNode),
        .output = TexScalar,
        .params = {
            { "axes", offsetof(TerrainStampNode, axes), 16, BOX_TEXTURE_PARAM_F32 }
        },
        .function = "box_terrain_stamp",
        .file = "etc/shaders/texture_nodes/terrain_stamp.wgsl",
        .texture = "texture",
        .texture_offset = offsetof(TerrainStampNode, texture),
        .linear = "linear",
        .linear_offset = offsetof(TerrainStampNode, linear),
        .window = box_terrain_stamp_node_window,
        .window_size = 1
    });
}
