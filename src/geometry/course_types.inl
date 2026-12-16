typedef struct box_shape_value_t {
    const void *ptr;
    const Courses *courses;
    ecs_entity_t entity;
} box_shape_value_t;

typedef struct box_mesh_key_t {
    box_shape_key_buf_t *buf;
    const Courses *courses;
} box_mesh_key_t;

void box_mesh_courses(const box_shape_input_t *in, ecs_entity_t component,
    const Courses *courses, box_mesh_t *mesh);
