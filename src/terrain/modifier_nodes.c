/**
 * @file terrain/modifier_nodes.c
 * @brief The node kinds of texture graphs the height modifiers lower to: the tiles of the deltas
 * of a sculpt, the image of a stamp, the lists of modifiers and the final heights they make.
 */

#include "modifier.h"
#include <math.h>

ECS_COMPONENT_DECLARE(TerrainSculptNode);
ECS_COMPONENT_DECLARE(TerrainStampNode);
ECS_COMPONENT_DECLARE(TerrainModifiersNode);
ECS_COMPONENT_DECLARE(TerrainHeightsNode);
ECS_COMPONENT_DECLARE(TerrainAnchor);
ECS_COMPONENT_DECLARE(TerrainAnchorNode);
ECS_COMPONENT_DECLARE(TerrainGateNode);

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

/** Write the window element of a modifiers node: the origin of the window from the point the
 * positions of its steps are relative to, computed in double precision.
 *
 * @param node The TerrainModifiersNode
 * @param origin World x and z of the origin of the window
 * @param out Receives one vec4
 */
static void box_terrain_modifiers_node_window(
    const void *node,
    const double origin[2],
    uint32_t *out)
{
    const TerrainModifiersNode *n = node;
    float o[2] = { (float)(origin[0] - n->x), (float)(origin[1] - n->z) };
    ecs_os_memcpy(out, o, ECS_SIZEOF(o));
}

/** Write the window element of a heights node: the origin of the window from the first texel of
 * its texture, computed in double precision.
 *
 * @param node The TerrainHeightsNode
 * @param origin World x and z of the origin of the window
 * @param out Receives one vec4
 */
static void box_terrain_heights_node_window(
    const void *node,
    const double origin[2],
    uint32_t *out)
{
    const TerrainHeightsNode *n = node;
    float o[2] = { (float)(origin[0] - n->x), (float)(origin[1] - n->z) };
    ecs_os_memcpy(out, o, ECS_SIZEOF(o));
}

void box_terrain_nodes_import(
    ecs_world_t *world)
{
    ECS_COMPONENT_DEFINE(world, TerrainSculptNode);
    ECS_COMPONENT_DEFINE(world, TerrainStampNode);
    ECS_COMPONENT_DEFINE(world, TerrainModifiersNode);
    ECS_COMPONENT_DEFINE(world, TerrainHeightsNode);
    ECS_COMPONENT_DEFINE(world, TerrainAnchor);
    ECS_COMPONENT_DEFINE(world, TerrainAnchorNode);
    ECS_COMPONENT_DEFINE(world, TerrainGateNode);
    box_owned_hooks(world, TerrainModifiersNode,
        BOX_OWNED_VEC(TerrainModifiersNode, steps, box_terrain_step_word_t));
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

    box_texture_node_register(world, &(box_texture_node_desc_t){
        .component = ecs_id(TerrainModifiersNode),
        .output = TexScalar,
        .inputs = {
            { "height", offsetof(TerrainModifiersNode, height), TexAny },
            { "source", offsetof(TerrainModifiersNode, source), TexAny }
        },
        .array = {
            .name = "steps",
            .offset = offsetof(TerrainModifiersNode, steps),
            .size = ECS_SIZEOF(box_terrain_step_word_t),
            .max = BOX_TERRAIN_STEP_WORDS
        },
        .function = "box_terrain_modifiers",
        .file = "etc/shaders/texture_nodes/terrain_modifiers.wgsl",
        .window = box_terrain_modifiers_node_window,
        .window_size = 1
    });

    box_texture_node_register(world, &(box_texture_node_desc_t){
        .component = ecs_id(TerrainHeightsNode),
        .output = TexScalar,
        .params = {
            { "extent", offsetof(TerrainHeightsNode, extent), 8, BOX_TEXTURE_PARAM_F32 },
            { "serial", offsetof(TerrainHeightsNode, serial), 8, BOX_TEXTURE_PARAM_U32 }
        },
        .function = "box_terrain_heights",
        .file = "etc/shaders/texture_nodes/terrain_heights.wgsl",
        .texture = "texture",
        .texture_offset = offsetof(TerrainHeightsNode, texture),
        .linear = "linear",
        .linear_offset = offsetof(TerrainHeightsNode, linear),
        .window = box_terrain_heights_node_window,
        .window_size = 1
    });

    box_texture_node_register(world, &(box_texture_node_desc_t){
        .component = ecs_id(TerrainAnchorNode),
        .output = TexVector,
        .function = "box_terrain_anchor",
        .file = "etc/shaders/texture_nodes/terrain_anchor.wgsl",
        .texture = "texture",
        .texture_offset = offsetof(TerrainAnchorNode, texture),
        .linear = "linear",
        .linear_offset = offsetof(TerrainAnchorNode, linear)
    });

    box_texture_node_register(world, &(box_texture_node_desc_t){
        .component = ecs_id(TerrainGateNode),
        .output = TexVector,
        .params = {
            { "height", offsetof(TerrainGateNode, height), 16, BOX_TEXTURE_PARAM_F32 },
            { "slope", offsetof(TerrainGateNode, slope), 16, BOX_TEXTURE_PARAM_F32 },
            { "gate", offsetof(TerrainGateNode, gate), 16, BOX_TEXTURE_PARAM_F32 }
        },
        .function = "box_terrain_gate",
        .file = "etc/shaders/texture_nodes/terrain_gate.wgsl",
        .texture = "texture",
        .texture_offset = offsetof(TerrainGateNode, texture),
        .linear = "linear",
        .linear_offset = offsetof(TerrainGateNode, linear)
    });
}
