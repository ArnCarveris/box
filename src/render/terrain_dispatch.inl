static bool box_gpu_resolve_ready(box_gpu_t *gpu, box_gpu_terrain_resolve_t *r)
{
    WGPUShaderStage c = WGPUShaderStage_Compute;
    if (!r->stack_layout) {
        WGPUBindGroupLayoutEntry stack[BOX_GPU_RESOLVE_STACK_BINDINGS] = {
            box_gpu_entry_dynamic(0, c, sizeof(box_gpu_resolve_params_t)),
            box_gpu_entry_storage(1, c)
        };
        for (uint32_t i = 0; i < BOX_TERRAIN_STACK_IMAGES; i ++) {
            stack[2 + i] = box_gpu_entry_texture(4 + i, c,
                WGPUTextureSampleType_UnfilterableFloat, WGPUTextureViewDimension_2D);
        }

        WGPUBindGroupLayoutEntry cells[] = {
            box_gpu_entry_storage(1, c),
            box_gpu_entry_storage(2, c),
            box_gpu_entry_storage_texture(3, c, WGPUStorageTextureAccess_WriteOnly,
                WGPUTextureFormat_RGBA8Unorm, WGPUTextureViewDimension_2D),
            box_gpu_entry_readonly(18, c, sizeof(box_gpu_resolve_window_t))
        };
        r->stack_layout = box_gpu_bind_layout_create(gpu, &(WGPUBindGroupLayoutDescriptor){
            .entryCount = BOX_GPU_RESOLVE_STACK_BINDINGS, .entries = stack });
        r->cells_layout = box_gpu_bind_layout_create(gpu, &(WGPUBindGroupLayoutDescriptor){
            .entryCount = 4, .entries = cells });
        r->stack_pipeline_layout = box_gpu_pipeline_layout1(gpu, r->stack_layout);
        r->cells_pipeline_layout = box_gpu_pipeline_layout1(gpu, r->cells_layout);
        r->scratch = wgpuDeviceCreateBuffer(gpu->device, &(WGPUBufferDescriptor){
            .size = BOX_GPU_RESOLVE_WORDS * 4u, .usage = WGPUBufferUsage_Storage });
        r->deficits = wgpuDeviceCreateBuffer(gpu->device, &(WGPUBufferDescriptor){
            .size = BOX_GPU_RESOLVE_CELLS * 4u,
            .usage = WGPUBufferUsage_Storage | WGPUBufferUsage_CopySrc });
    }

    box_gpu_compute_entry_t set[] = {
        { .layout = r->stack_pipeline_layout, .entry = "cs_stack" },
        { .layout = r->cells_pipeline_layout, .entry = "cs_pins" },
        { .layout = r->cells_pipeline_layout, .entry = "cs_palette" },
        { .layout = r->cells_pipeline_layout, .entry = "cs_weights" },
        { .layout = r->stack_pipeline_layout, .entry = "cs_stack4" },
        { .layout = r->stack_pipeline_layout, .entry = "cs_stack16" }
    };

    return box_gpu_compute_set_update(gpu, &r->pipelines, BOX_RENDER_SHADER_TERRAIN_RESOLVE,
        set, 6);
}

static uint32_t box_gpu_resolve_upload(box_gpu_t *gpu, box_gpu_terrain_resolve_t *r,
    const void *data, uint64_t bytes)
{
    uint64_t size = (bytes + 255u) & ~255ull;
    if (r->params_used + size > r->params_size) {
        BOX_GPU_RELEASE(r->params, wgpuBufferRelease);
        r->params_size = r->params_size ? r->params_size * 2u : 65536u;
        r->params = wgpuDeviceCreateBuffer(gpu->device, &(WGPUBufferDescriptor){
            .usage = WGPUBufferUsage_Uniform | WGPUBufferUsage_Storage | WGPUBufferUsage_CopyDst,
            .size = r->params_size });
        r->params_used = 0;
    }

    uint32_t offset = (uint32_t)r->params_used;
    box_gpu_queue_write_buffer(gpu->queue, r->params, offset, data, bytes);
    r->params_used += size;

    return offset;
}

static void box_gpu_resolve_flush(box_gpu_t *gpu, box_gpu_terrain_resolve_t *r)
{
    if (!r->count) {
        return;
    }

    uint64_t size = r->count * sizeof(box_gpu_resolve_window_t);
    uint32_t offset = box_gpu_resolve_upload(gpu, r, r->jobs, size);
    WGPUBindGroupEntry bindings[] = {
        { .binding = 1, .buffer = r->scratch, .size = BOX_GPU_RESOLVE_WORDS * 4u },
        { .binding = 2, .buffer = r->deficits, .size = BOX_GPU_RESOLVE_CELLS * 4u },
        { .binding = 3, .textureView = r->atlas },
        { .binding = 18, .buffer = r->params, .offset = offset, .size = size }
    };
    WGPUBindGroup group = wgpuDeviceCreateBindGroup(gpu->device, &(WGPUBindGroupDescriptor){
        .layout = r->cells_layout, .entryCount = 4, .entries = bindings });
    WGPUCommandEncoder encoder = box_gpu_frame_encoder(gpu);
    const char *labels[] = { "terrain pins", "terrain palette", "terrain weights" };
    uint32_t n = r->cells;
    uint32_t groups[] = { (n + 10u) / 8u, n + 2u, n };
    for (int i = r->words ? 0 : 2; i < 3; i ++) {
        WGPUComputePassEncoder pass = box_gpu_compute_pass(gpu, encoder, NULL, labels[i]);
        box_gpu_compute_bind_pipeline(pass, box_gpu_compute_set_pipeline(&r->pipelines, i + 1));
        box_gpu_compute_bind_group(pass, 0, group, 0, NULL);
        box_gpu_compute_dispatch(pass, groups[i], groups[i], r->count);
        box_gpu_compute_pass_end(pass);
        r->draws ++;
    }

    wgpuBindGroupRelease(group);
    r->count = r->words = r->cells = 0;
    r->atlas = NULL;
}

static void box_gpu_resolve_record(box_gpu_t *gpu, box_gpu_terrain_resolve_t *r,
    const box_gpu_resolve_level_t *lv, box_gpu_texture_t **rules)
{
    const box_render_terrain_stack_t *st = lv->stack;
    uint32_t n = lv->cells;
    uint32_t weights = lv->texels * lv->texels * ((st->materials + 3u) / 4u);
    uint32_t pins = (n + 3u) * (n + 3u);
    uint32_t words = st->materials == 1 ? 0 : weights + pins + (n + 2u) * (n + 2u);
    if (r->count == BOX_GPU_RESOLVE_BATCH || r->words + words > BOX_GPU_RESOLVE_WORDS ||
        (r->count && r->atlas != lv->atlas))
    {
        box_gpu_resolve_flush(gpu, r);
    }

    box_gpu_resolve_window_t *job = &r->jobs[r->count ++];
    *job = (box_gpu_resolve_window_t){
        .geo = { lv->texels, lv->cell, n, st->materials },
        .offsets = { r->words, r->words + weights, r->words + weights + pins,
            (uint32_t)lv->deficit },
        .atlas = { lv->weights[0], lv->weights[1], lv->ids[0], lv->ids[1] },
        .run = { 0, 0, 0, st->fallback }
    };
    ecs_os_memcpy(job->ids, st->ids, ECS_SIZEOF(job->ids));
    r->words += words;
    box_terrain_work_t *work = &gpu->terrain->plan.work;
    if ((int32_t)r->words > work->peak_words) {
        work->peak_words = (int32_t)r->words;
    }
    r->atlas = lv->atlas;
    r->cells = n > r->cells ? n : r->cells;
    if (!words) {
        return;
    }

    WGPUTextureView blank = box_gpu_placeholder_view(gpu, &(box_gpu_placeholder_t){
        .format = WGPUTextureFormat_RGBA8Unorm });
    WGPUComputePassEncoder pass = box_gpu_compute_pass(gpu, box_gpu_frame_encoder(gpu),
        NULL, "terrain stack");
    int32_t pipeline = st->materials <= 4 ? 4 : st->materials <= 16 ? 5 : 0;
    box_gpu_compute_bind_pipeline(pass, box_gpu_compute_set_pipeline(&r->pipelines, pipeline));
    for (uint32_t p = 0; p < st->passes; p ++) {
        box_gpu_resolve_params_t params = { .job = *job };
        params.job.run[0] = p + 1u == st->passes;
        params.job.run[2] = p > 0;
        uint32_t first = st->first[p], end = st->first[p + 1];
        for (uint32_t k = 0; k < st->count; k ++) {
            uint32_t op = st->ops[k], input = op & BOX_TERRAIN_OP_INPUT;
            if (input / 4u >= first && input / 4u < end) {
                params.ops[params.job.run[1] ++] = op - first * 4u;
            }
        }

        ecs_os_memcpy(params.keep, st->keep, ECS_SIZEOF(params.keep));
        uint32_t offset = box_gpu_resolve_upload(gpu, r, &params, sizeof(params));
        WGPUBindGroupEntry bindings[BOX_GPU_RESOLVE_STACK_BINDINGS] = {
            { .binding = 0, .buffer = r->params, .size = sizeof(params) },
            { .binding = 1, .buffer = r->scratch, .size = BOX_GPU_RESOLVE_WORDS * 4u }
        };
        for (uint32_t i = 0; i < BOX_TERRAIN_STACK_IMAGES; i ++) {
            box_gpu_texture_t *tex = first + i < end ? rules[first + i] : NULL;
            bindings[i + 2u] = (WGPUBindGroupEntry){ .binding = i + 4u,
                .textureView = tex ? box_gpu_texture_level_view(tex->texture, tex->format,
                    0, 1, tex->layer) : blank };
        }

        WGPUBindGroup group = wgpuDeviceCreateBindGroup(gpu->device, &(WGPUBindGroupDescriptor){
            .layout = r->stack_layout, .entryCount = BOX_GPU_RESOLVE_STACK_BINDINGS,
            .entries = bindings });
        box_gpu_compute_bind_group(pass, 0, group, 1, &offset);
        uint32_t height = pipeline ? 8u : 4u;
        box_gpu_compute_dispatch(pass, (lv->texels + 7u) / 8u,
            (lv->texels + height - 1u) / height, 1);
        wgpuBindGroupRelease(group);
        for (uint32_t i = first; i < end; i ++) {
            wgpuTextureViewRelease(bindings[2u + i - first].textureView);
        }

        r->draws ++;
    }

    box_gpu_compute_pass_end(pass);
}
