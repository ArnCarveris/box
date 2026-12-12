/**
 * @file texture/graph_flow.c
 * @brief The TexFlow node kind of texture graphs: line integral convolution along a field, and
 * the TexTransmittance node kind: the light of a point source through a density field.
 */

#include "texture.h"

/** Get the type of the value of a TexFlow node: the type of its input, not of its field.
 *
 * @param node The TexFlow
 * @param inputs Type of the node of each input, TexAny for none
 * @return The type
 */
static TextureValueType box_texture_flow_type(
    const void *node,
    const TextureValueType *inputs)
{
    (void)node;

    return box_texture_graph_follow(inputs, 1u);
}

/** Get the reach of a TexFlow node on DomainWorld: its reach in meters, and a texel the
 * streak reads between.
 *
 * @param node The TexFlow
 * @param texel Meters between neighbouring texels
 * @return Texels
 */
static float box_texture_flow_reach(
    const void *node,
    float texel)
{
    const TexFlow *flow = node;

    return flow->reach > 0 ? flow->reach / texel + 1.0f : 0.0f;
}

/** Get the reach of a TexTransmittance node on DomainWorld: none, its path to the source has
 * no bound, so it fails a graph there.
 *
 * @param node The TexTransmittance
 * @param texel Meters between neighbouring texels
 * @return -1
 */
static float box_texture_transmittance_reach(
    const void *node,
    float texel)
{
    (void)node;
    (void)texel;

    return -1.0f;
}

void box_texture_flow_register(
    ecs_world_t *world)
{
    box_texture_node_register(world, &(box_texture_node_desc_t){
        .component = ecs_id(TexFlow),
        .output = TexAny,
        .output_type = box_texture_flow_type,
        .inputs = {
            { "input", offsetof(TexFlow, input), TexAny, "input_value",
                offsetof(TexFlow, input_value) },
            { "field", offsetof(TexFlow, field), TexVector, "field_value",
                offsetof(TexFlow, field_value) },
            { "length", offsetof(TexFlow, length), TexScalar, "length_value",
                offsetof(TexFlow, length_value) }
        },
        .params = {{ "reach", offsetof(TexFlow, reach), 4, BOX_TEXTURE_PARAM_F32 }},
        .function = "box_tex_flow",
        .file = "etc/shaders/texture_nodes/flow.wgsl",
        .flags = BOX_TEXTURE_NODE_NEIGHBOURHOOD,
        .reach = box_texture_flow_reach
    });

    box_texture_node_register(world, &(box_texture_node_desc_t){
        .component = ecs_id(TexTransmittance),
        .output = TexScalar,
        .inputs = {
            { "density", offsetof(TexTransmittance, density), TexScalar, "density_value",
                offsetof(TexTransmittance, density_value) }
        },
        .params = {
            { "light", offsetof(TexTransmittance, light), 12, BOX_TEXTURE_PARAM_F32 },
            { "absorption", offsetof(TexTransmittance, absorption), 4,
                BOX_TEXTURE_PARAM_F32 },
            { "range", offsetof(TexTransmittance, range), 4, BOX_TEXTURE_PARAM_F32 },
            { "steps", offsetof(TexTransmittance, steps), 4, BOX_TEXTURE_PARAM_I32 }
        },
        .function = "box_tex_transmittance",
        .file = "etc/shaders/texture_nodes/transmittance.wgsl",
        .flags = BOX_TEXTURE_NODE_NEIGHBOURHOOD,
        .reach = box_texture_transmittance_reach
    });
}
