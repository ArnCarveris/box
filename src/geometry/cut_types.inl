typedef struct BoxCutTable {
    ecs_vec_t data;
    ecs_vec_t targets;
    ecs_vec_t sources;
    ecs_vec_t masks;
    ecs_vec_t watched;
    bool dirty;
} BoxCutTable;

extern ECS_COMPONENT_DECLARE(BoxCutTable);

bool box_cut_contains(const ecs_world_t *w, uint32_t offset, const vec3 world);
bool box_cut_contains_except(
    const ecs_world_t *w, uint32_t offset, const vec3 world, ecs_entity_t ignore);
