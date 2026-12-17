typedef struct TerrainWeightNode {
    ecs_entity_t weight;
    float value;
    float amount;
    float frequency;
    int32_t seed;
    float edges[2];
    int32_t octaves;
} TerrainWeightNode;

static ECS_COMPONENT_DECLARE(TerrainWeightNode);

static void box_terrain_weight_window(
    const void *ptr,
    const double origin[2],
    uint32_t *out)
{
    const TerrainWeightNode *n = ptr;
    if (n->frequency > 0) {
        box_texture_window_lattice(origin, n->frequency, 2.0f, n->octaves, out);
    }
}

void box_terrain_weight_node_kind(
    ecs_world_t *world)
{
    box_texture_node_register(world, &(box_texture_node_desc_t){
        .component = ecs_id(TerrainWeightNode),
        .output = TexScalar,
        .inputs = {
            { "weight", offsetof(TerrainWeightNode, weight), TexScalar, "value",
                offsetof(TerrainWeightNode, value) }
        },
        .params = {
            { "frequency", offsetof(TerrainWeightNode, frequency), 4, BOX_TEXTURE_PARAM_F32 },
            { "seed", offsetof(TerrainWeightNode, seed), 4, BOX_TEXTURE_PARAM_I32 },
            { "edges", offsetof(TerrainWeightNode, edges), 8, BOX_TEXTURE_PARAM_F32 },
            { "amount", offsetof(TerrainWeightNode, amount), 4, BOX_TEXTURE_PARAM_F32 },
            { "octaves", offsetof(TerrainWeightNode, octaves), 4, BOX_TEXTURE_PARAM_I32 }
        },
        .function = "box_tex_noise_weight",
        .file = "etc/shaders/texture_nodes/noise.wgsl",
        .window = box_terrain_weight_window,
        .window_size = BOX_TERRAIN_NOISE_OCTAVES
    });
}

static ecs_entity_t box_terrain_lower_weight(
    box_terrain_lowering_t *l,
    ecs_entity_t weight,
    float amount,
    const BiomeNoise *n)
{
    TerrainWeightNode node = { .weight = weight, .value = 1.0f, .amount = amount };
    if (isfinite(n->scale) && n->scale > 0.0f) {
        float fade = isfinite(n->fade) && n->fade > 0.0f ? n->fade : 0.0f;
        float threshold = isfinite(n->threshold) ? n->threshold : 0.5f;
        node.frequency = 1.0f / n->scale;
        node.seed = n->seed;
        node.octaves = BOX_TERRAIN_NOISE_OCTAVES;
        node.edges[0] = threshold - fade;
        node.edges[1] = threshold + fade;
    }

    ecs_entity_t result = box_terrain_lower_node(l);
    ecs_set_ptr(l->world, result, TerrainWeightNode, &node);

    return result;
}
