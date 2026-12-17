typedef struct box_gpu_resolve_window_t {
    uint32_t geo[4];
    uint32_t offsets[4];
    uint32_t atlas[4];
    uint32_t run[4];
    uint32_t ids[16];
} box_gpu_resolve_window_t;

typedef struct box_gpu_resolve_params_t {
    box_gpu_resolve_window_t job;
    uint32_t ops[BOX_RENDER_TERRAIN_OPS];
    uint32_t keep[BOX_RENDER_TERRAIN_AREAS][2];
} box_gpu_resolve_params_t;

_Static_assert(sizeof(box_gpu_resolve_window_t) == 128, "Window stride");
_Static_assert(sizeof(box_gpu_resolve_params_t) == 768, "Resolve stride");

typedef struct box_gpu_resolve_entry_t {
    ecs_entity_t tile;
    uint32_t cells;
    uint32_t control;
    uint32_t base;
} box_gpu_resolve_entry_t;

typedef struct box_gpu_terrain_resolve_t {
    WGPUBindGroupLayout stack_layout;
    WGPUBindGroupLayout cells_layout;
    WGPUPipelineLayout stack_pipeline_layout;
    WGPUPipelineLayout cells_pipeline_layout;
    box_gpu_compute_set_t pipelines;
    box_gpu_resolve_window_t jobs[BOX_GPU_RESOLVE_BATCH];
    WGPUBuffer scratch;
    WGPUBuffer deficits;
    WGPUTextureView atlas;
    uint32_t cells, count, words, deficit_cells;
    WGPUBuffer params;
    uint64_t params_size;
    uint64_t params_used;
    ecs_vec_t entries;
    ecs_vec_t reads;
    ecs_vec_t wanted;
    uint32_t serial;
    int32_t resolved;
    int32_t draws;
    ecs_vec_t budgets;
    ecs_vec_t requests;
    ecs_vec_t controls;
    ecs_vec_t resolves;
} box_gpu_terrain_resolve_t;

typedef struct box_gpu_resolve_level_t {
    const box_render_terrain_stack_t *stack;
    uint32_t cells;
    uint32_t cell;
    uint32_t texels;
    WGPUTextureView atlas;
    uint32_t weights[2];
    uint32_t ids[2];
    int32_t deficit;
} box_gpu_resolve_level_t;
