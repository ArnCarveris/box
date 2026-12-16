static inline ecs_entity_t pcg_target(ecs_value_t value)
{
    return value.type == ecs_id(ecs_entity_t) && value.ptr
        ? *(ecs_entity_t*)value.ptr : value.type;
}
