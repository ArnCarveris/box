static void box_gpu_resolve_draw(
    box_gpu_t *gpu,
    WGPUCommandEncoder encoder,
    WGPURenderPipeline pipeline,
    WGPUTextureView target,
    WGPUBindGroup group,
    uint32_t offset,
    const uint32_t *rect,
    const char *label)
{
    WGPURenderPassColorAttachment attachment = {
        .view = target,
        .depthSlice = WGPU_DEPTH_SLICE_UNDEFINED,
        .loadOp = WGPULoadOp_Load,
        .storeOp = WGPUStoreOp_Store
    };
    WGPURenderPassEncoder pass = box_gpu_render_pass(gpu, encoder,
        &(WGPURenderPassDescriptor){
            .colorAttachmentCount = 1,
            .colorAttachments = &attachment
        }, label);
    box_gpu_pass_bind_pipeline(pass, pipeline);
    box_gpu_pass_bind_group(pass, 0, group, 1, &offset);
    wgpuRenderPassEncoderSetViewport(pass, (float)rect[0], (float)rect[1], (float)rect[2],
        (float)rect[3], 0.0f, 1.0f);
    wgpuRenderPassEncoderSetScissorRect(pass, rect[0], rect[1], rect[2], rect[3]);
    box_gpu_pass_draw(pass, 3, 1, 0, 0);
    wgpuRenderPassEncoderEnd(pass);
    wgpuRenderPassEncoderRelease(pass);
    wgpuBindGroupRelease(group);
    gpu->terrain->resolve->draws ++;
}
