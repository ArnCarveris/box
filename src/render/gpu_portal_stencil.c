/**
 * @file render/gpu_portal_stencil.c
 * @brief Portal marks of the webgpu backend, see gpu_portal_stencil.h.
 */

#include "gpu_portal_stencil.h"
#include "../portal/portal.h"
#include "gpu_cull.h"
#include "gpu_grass.h"
#include "gpu_layout.h"

#ifdef BOX_RENDER_WGPU

/** Color formats the marks have pipelines for: the formats of the targets and the HDR format */
#define BOX_GPU_PORTAL_STENCIL_FORMATS (4)

/** Draws of one mark */
#define BOX_GPU_PORTAL_STENCIL_STEPS (3)

/** Draws that close the opening of a warp before the last of a mark: one per region, then one */
#define BOX_GPU_PORTAL_STENCIL_CLOSES (2)

/** Vertices the buffer has room for at least */
#define BOX_GPU_PORTAL_STENCIL_MIN_VERTS (256)

/** Positions the marks in clip space with the matrix that leads the View of the mesh shaders */
static const char *box_gpu_portal_stencil_wgsl =
    "struct View {\n"
    "    view_proj: mat4x4f,\n"
    "}\n"
    "\n"
    "@group(0) @binding(0) var<uniform> view: View;\n"
    "\n"
    "@vertex\n"
    "fn vs(@location(0) position: vec4f) -> @builtin(position) vec4f {\n"
    "    return view.view_proj * vec4f(position.xyz, 1.0);\n"
    "}\n"
    "\n"
    "@vertex\n"
    "fn vs_far(@location(0) position: vec4f) -> @builtin(position) vec4f {\n"
    "    let p = view.view_proj * vec4f(position.xyz, 1.0);\n"
    "    return vec4f(p.xy, 0.0, p.w);\n"
    "}\n"
    "\n"
    "@fragment\n"
    "fn fs() -> @location(0) vec4f {\n"
    "    return vec4f(0.0);\n"
    "}\n";

/** The pipelines of the marks for one color format */
typedef struct box_gpu_portal_stencil_format_t {
    WGPUTextureFormat format;       /**< Color format, Undefined for an unused slot */
    WGPURenderPipeline steps[BOX_GPU_PORTAL_STENCIL_STEPS]; /**< A, B and C */
} box_gpu_portal_stencil_format_t;

struct box_gpu_portal_stencil_t {
    WGPUShaderModule shader;        /**< The shader of the marks */
    WGPUPipelineLayout layout;      /**< Only the view layout at 0, without its sampled
                                     *   textures (box_gpu_layout_pipeline), owned by the
                                     *   backend */
    box_gpu_portal_stencil_format_t formats[BOX_GPU_PORTAL_STENCIL_FORMATS]; /**< Pipelines */
    box_gpu_portal_stencil_format_t depth; /**< Pipelines of a depth prepass, no color target */
    WGPURenderPipeline closes[BOX_GPU_PORTAL_STENCIL_CLOSES]; /**< Those that close a warp */
    WGPUBuffer verts;               /**< Vertices of the marks of the packet, vec4 */
    uint64_t size;                  /**< Bytes of the vertex buffer */
    uint64_t used;                  /**< Bytes uploaded in this frame */
};

void box_gpu_portal_stencil_init(
    box_gpu_t *gpu)
{
    box_gpu_portal_stencil_t *s = ecs_os_calloc_t(box_gpu_portal_stencil_t);
    WGPUShaderSourceWGSL wgsl = {
        .chain = { .sType = WGPUSType_ShaderSourceWGSL },
        .code = { .data = box_gpu_portal_stencil_wgsl, .length = WGPU_STRLEN }
    };
    WGPUShaderModuleDescriptor desc = {
        .nextInChain = &wgsl.chain,
        .label = { .data = "portal_stencil", .length = WGPU_STRLEN }
    };

    s->shader = wgpuDeviceCreateShaderModule(gpu->device, &desc);
    s->layout = box_gpu_layout_pipeline(gpu, box_gpu_layout_get(gpu, &gpu->view_layout, 1),
        &(box_gpu_layout_use_t){0});

    gpu->portal_stencil = s;
}

void box_gpu_portal_stencil_fini(
    box_gpu_t *gpu)
{
    box_gpu_portal_stencil_t *s = gpu->portal_stencil;
    int32_t i, k;

    if (!s) {
        goto done;
    }

    for (i = 0; i < BOX_GPU_PORTAL_STENCIL_FORMATS; i ++) {
        for (k = 0; k < BOX_GPU_PORTAL_STENCIL_STEPS; k ++) {
            if (s->formats[i].steps[k]) {
                box_gpu_layout_pipeline_remove(gpu, s->formats[i].steps[k]);
                wgpuRenderPipelineRelease(s->formats[i].steps[k]);
            }
        }
    }

    for (k = 0; k < BOX_GPU_PORTAL_STENCIL_STEPS; k ++) {
        if (s->depth.steps[k]) {
            box_gpu_layout_pipeline_remove(gpu, s->depth.steps[k]);
            wgpuRenderPipelineRelease(s->depth.steps[k]);
        }
    }

    for (k = 0; k < BOX_GPU_PORTAL_STENCIL_CLOSES; k ++) {
        if (s->closes[k]) {
            box_gpu_layout_pipeline_remove(gpu, s->closes[k]);
            wgpuRenderPipelineRelease(s->closes[k]);
        }
    }

    if (s->verts) {
        wgpuBufferRelease(s->verts);
    }

    wgpuShaderModuleRelease(s->shader);
    ecs_os_free(s);
    gpu->portal_stencil = NULL;
done:
    return;
}

/** Create the pipeline of one draw of a mark.
 *
 * @param gpu The backend
 * @param format The color format of the pass, Undefined for a depth prepass without a color
 * target
 * @param step 0 for A, 1 for B, 2 for C, 3 for A in a region at any depth, 4 for B at the depth of
 * the vertices
 * @return The pipeline
 */
static WGPURenderPipeline box_gpu_portal_stencil_pipeline(
    box_gpu_t *gpu,
    WGPUTextureFormat format,
    int32_t step)
{
    box_gpu_portal_stencil_t *s = gpu->portal_stencil;
    bool tests = step == 0 || step == 3;
    bool writes = step == 1 || step == 4;
    WGPUStencilFaceState face = {
        .compare = WGPUCompareFunction_Equal,
        .failOp = WGPUStencilOperation_Keep,
        .depthFailOp = WGPUStencilOperation_Keep,
        .passOp = tests ? WGPUStencilOperation_Invert
            : writes ? WGPUStencilOperation_Replace
            : WGPUStencilOperation_Zero
    };
    WGPUDepthStencilState depth = {
        .format = BOX_GPU_DEPTH_FORMAT,
        .depthWriteEnabled = writes ? WGPUOptionalBool_True : WGPUOptionalBool_False,
        .depthCompare = step == 0
            ? WGPUCompareFunction_GreaterEqual : WGPUCompareFunction_Always,
        .stencilFront = face,
        .stencilBack = face,
        .stencilReadMask = step == 0
            ? BOX_RENDER_STENCIL_REGION | BOX_RENDER_STENCIL_DRY
            : step == 3 ? BOX_RENDER_STENCIL_REGION : BOX_RENDER_STENCIL_MARK,
        .stencilWriteMask = writes
            ? BOX_RENDER_STENCIL_REGION | BOX_RENDER_STENCIL_DRY : BOX_RENDER_STENCIL_MARK
    };
    WGPUVertexAttribute attribute = {
        .format = WGPUVertexFormat_Float32x4,
        .offset = 0,
        .shaderLocation = 0
    };
    WGPUVertexBufferLayout buffer = {
        .stepMode = WGPUVertexStepMode_Vertex,
        .arrayStride = sizeof(vec4),
        .attributeCount = 1,
        .attributes = &attribute
    };
    WGPUColorTargetState target = {
        .format = format,
        .writeMask = WGPUColorWriteMask_None
    };
    WGPUFragmentState fragment = {
        .module = s->shader,
        .entryPoint = { .data = "fs", .length = WGPU_STRLEN },
        .targetCount = 1,
        .targets = &target
    };
    WGPURenderPipelineDescriptor desc = {
        .label = { .data = "portal_stencil", .length = WGPU_STRLEN },
        .layout = s->layout,
        .vertex = {
            .module = s->shader,
            .entryPoint = { .data = step == 1 ? "vs_far" : "vs", .length = WGPU_STRLEN },
            .bufferCount = 1,
            .buffers = &buffer
        },
        .primitive = {
            .topology = WGPUPrimitiveTopology_TriangleList,
            .frontFace = WGPUFrontFace_CCW,
            .cullMode = WGPUCullMode_None
        },
        .depthStencil = &depth,
        .multisample = { .count = 1, .mask = 0xFFFFFFFF },
        .fragment = format == WGPUTextureFormat_Undefined ? NULL : &fragment
    };

    WGPURenderPipeline result = wgpuDeviceCreateRenderPipeline(gpu->device, &desc);
    box_gpu_layout_pipeline_add(gpu, result, s->layout);

    return result;
}

/** Get the pipelines of the marks for a color format, created on first use.
 *
 * @param gpu The backend
 * @param format The color format of the pass, Undefined for a depth prepass
 * @return The pipelines, NULL when every slot holds another format
 */
static const box_gpu_portal_stencil_format_t* box_gpu_portal_stencil_format(
    box_gpu_t *gpu,
    WGPUTextureFormat format)
{
    box_gpu_portal_stencil_t *s = gpu->portal_stencil;
    box_gpu_portal_stencil_format_t *result = NULL;
    int32_t i, k;

    if (format == WGPUTextureFormat_Undefined) {
        if (!s->depth.steps[0]) {
            for (k = 0; k < BOX_GPU_PORTAL_STENCIL_STEPS; k ++) {
                s->depth.steps[k] = box_gpu_portal_stencil_pipeline(gpu, format, k);
            }
        }

        result = &s->depth;
        goto done;
    }

    for (i = 0; i < BOX_GPU_PORTAL_STENCIL_FORMATS && !result; i ++) {
        box_gpu_portal_stencil_format_t *f = &s->formats[i];

        if (f->format == format) {
            result = f;
        } else if (f->format == WGPUTextureFormat_Undefined) {
            f->format = format;
            for (k = 0; k < BOX_GPU_PORTAL_STENCIL_STEPS; k ++) {
                f->steps[k] = box_gpu_portal_stencil_pipeline(gpu, format, k);
            }

            result = f;
        }
    }

done:
    return result;
}

void box_gpu_portal_stencil_upload(
    box_gpu_t *gpu,
    const box_render_packet_t *packet)
{
    box_gpu_portal_stencil_t *s = gpu->portal_stencil;
    int32_t count = ecs_vec_count(&packet->portal_mark_verts);
    uint64_t bytes = (uint64_t)count * sizeof(vec4);

    s->used = 0;
    if (!count) {
        goto done;
    }

    if (bytes > s->size) {
        uint64_t size = BOX_GPU_PORTAL_STENCIL_MIN_VERTS * sizeof(vec4);

        while (size < bytes) {
            size *= 2;
        }

        if (s->verts) {
            wgpuBufferRelease(s->verts);
        }

        s->verts = wgpuDeviceCreateBuffer(gpu->device, &(WGPUBufferDescriptor){
            .label = { .data = "portal_stencil", .length = WGPU_STRLEN },
            .usage = WGPUBufferUsage_Vertex | WGPUBufferUsage_CopyDst,
            .size = size
        });
        s->size = size;
    }

    wgpuQueueWriteBuffer(gpu->queue, s->verts, 0,
        ecs_vec_first_t(&packet->portal_mark_verts, vec4), bytes);
    s->used = bytes;
done:
    return;
}

bool box_gpu_portal_stencil_draw(
    box_gpu_t *gpu,
    WGPURenderPassEncoder pass,
    WGPUTextureFormat format,
    const box_render_packet_t *packet,
    const box_render_view_t *v,
    int32_t level)
{
    box_gpu_portal_stencil_t *s = gpu->portal_stencil;
    const box_gpu_portal_stencil_format_t *f = NULL;
    bool result = false;
    int32_t i;

    if (!s || !v->mark_count || !s->used) {
        goto done;
    }

    f = box_gpu_portal_stencil_format(gpu, format);
    if (!f) {
        goto done;
    }

    for (i = 0; i < v->mark_count; i ++) {
        const box_render_portal_mark_t *mark = ecs_vec_get_t(&packet->portal_marks,
            box_render_portal_mark_t, v->mark_first + i);
        uint32_t first = (uint32_t)mark->first;
        uint32_t count = (uint32_t)mark->count;

        if (mark->level != level) {
            continue;
        }

        if (!result) {
            wgpuRenderPassEncoderSetVertexBuffer(pass, 0, s->verts, 0, s->used);
            result = true;
        }

        box_gpu_pass_bind_pipeline(pass, f->steps[0]);
        wgpuRenderPassEncoderSetStencilReference(pass, mark->parent);
        wgpuRenderPassEncoderDraw(pass, count, 1, first, 0);

        box_gpu_pass_bind_pipeline(pass, f->steps[1]);
        wgpuRenderPassEncoderSetStencilReference(pass, BOX_RENDER_STENCIL_MARK | mark->child);
        wgpuRenderPassEncoderDraw(pass, count, 1, first, 0);

        box_gpu_pass_bind_pipeline(pass, f->steps[2]);
        wgpuRenderPassEncoderSetStencilReference(pass, BOX_RENDER_STENCIL_MARK);
        wgpuRenderPassEncoderDraw(pass, count, 1, first, 0);
    }

    if (result) {
        wgpuRenderPassEncoderSetStencilReference(pass, 0);
    }

done:
    return result;
}

/** Draw the opening of a warp.
 *
 * @param pass The pass
 * @param pipeline The pipeline
 * @param v The view, seen through the warp
 * @param ref The stencil reference
 */
static void box_gpu_portal_stencil_opening(
    WGPURenderPassEncoder pass,
    WGPURenderPipeline pipeline,
    const box_render_view_t *v,
    uint32_t ref)
{
    box_gpu_pass_bind_pipeline(pass, pipeline);
    wgpuRenderPassEncoderSetStencilReference(pass, ref);
    wgpuRenderPassEncoderDraw(pass, BOX_RENDER_OPENING_VERTS, 1, (uint32_t)v->opening_first, 0);
}

void box_gpu_portal_stencil_open(
    box_gpu_t *gpu,
    WGPURenderPassEncoder pass,
    const box_render_view_t *v)
{
    box_gpu_portal_stencil_t *s = gpu->portal_stencil;
    const box_gpu_portal_stencil_format_t *f = box_gpu_portal_stencil_format(gpu,
        WGPUTextureFormat_Undefined);

    wgpuRenderPassEncoderSetVertexBuffer(pass, 0, s->verts, 0, s->used);
    box_gpu_portal_stencil_opening(pass, f->steps[0], v, v->opening_parent);
    box_gpu_portal_stencil_opening(pass, f->steps[1], v,
        BOX_RENDER_STENCIL_MARK | v->stencil_clear);
    box_gpu_portal_stencil_opening(pass, f->steps[2], v, BOX_RENDER_STENCIL_MARK);
}

void box_gpu_portal_stencil_close(
    box_gpu_t *gpu,
    const box_gpu_target_t *t,
    WGPUCommandEncoder encoder,
    const box_render_view_t *v,
    WGPUBindGroup group,
    int32_t slot)
{
    box_gpu_portal_stencil_t *s = gpu->portal_stencil;
    const box_gpu_portal_stencil_format_t *f = box_gpu_portal_stencil_format(gpu,
        WGPUTextureFormat_Undefined);
    WGPURenderPassDepthStencilAttachment depth = {
        .view = t->depth_attachment,
        .depthLoadOp = WGPULoadOp_Load,
        .depthStoreOp = WGPUStoreOp_Store,
        .stencilLoadOp = WGPULoadOp_Load,
        .stencilStoreOp = WGPUStoreOp_Store
    };
    WGPURenderPassDescriptor desc = { .depthStencilAttachment = &depth };
    WGPURenderPassEncoder pass = box_gpu_render_pass(gpu, encoder, &desc, "warp close");
    uint32_t offset = (uint32_t)(slot * BOX_GPU_VIEW_STRIDE);
    int32_t i;

    for (i = 0; i < BOX_GPU_PORTAL_STENCIL_CLOSES; i ++) {
        if (!s->closes[i]) {
            s->closes[i] = box_gpu_portal_stencil_pipeline(gpu, WGPUTextureFormat_Undefined,
                BOX_GPU_PORTAL_STENCIL_STEPS + i);
        }
    }

    box_gpu_pass_bind_group(pass, 0, group, 1, &offset);
    wgpuRenderPassEncoderSetVertexBuffer(pass, 0, s->verts, 0, s->used);
    for (i = v->region_base; i < v->region_end; i ++) {
        box_gpu_portal_stencil_opening(pass, s->closes[0], v, (uint32_t)i);
    }

    box_gpu_portal_stencil_opening(pass, s->closes[1], v,
        BOX_RENDER_STENCIL_MARK | v->opening_parent);
    box_gpu_portal_stencil_opening(pass, f->steps[2], v, BOX_RENDER_STENCIL_MARK);
    wgpuRenderPassEncoderEnd(pass);
    wgpuRenderPassEncoderRelease(pass);
}

WGPUStencilFaceState box_gpu_portal_stencil_face(void)
{
    WGPUStencilFaceState result = {
        .compare = WGPUCompareFunction_Equal,
        .failOp = WGPUStencilOperation_Keep,
        .depthFailOp = WGPUStencilOperation_Keep,
        .passOp = WGPUStencilOperation_Keep
    };

    return result;
}

int32_t box_gpu_portal_stencil_levels(
    const box_render_packet_t *packet,
    const box_render_view_t *v)
{
    int32_t i, result = 1;

    for (i = 0; v->region_count && i < v->mark_count; i ++) {
        const box_render_portal_mark_t *mark = ecs_vec_get_t(&packet->portal_marks,
            box_render_portal_mark_t, v->mark_first + i);

        if (mark->level + 1 > result) {
            result = mark->level + 1;
        }
    }

    return result;
}

/** Get what a view sees of a sector.
 *
 * @param packet The packet
 * @param v The view, which has portal regions
 * @param sector Index of the sector in the portal index
 * @return Its portal region, NULL for a sector the view does not see
 */
static const box_render_portal_region_t* box_gpu_portal_stencil_region(
    const box_render_packet_t *packet,
    const box_render_view_t *v,
    int32_t sector)
{
    const box_render_portal_region_t *result = NULL;

    if (sector < 0 || sector >= v->region_count) {
        goto done;
    }

    result = ecs_vec_get_t(&packet->portal_regions, box_render_portal_region_t,
        v->region_first + sector);
    if (!result->levels) {
        result = NULL;
    }

done:
    return result;
}

box_gpu_portal_test_t box_gpu_portal_stencil_test(
    const box_render_packet_t *packet,
    const box_render_view_t *v,
    uint32_t owner)
{
    box_gpu_portal_test_t result = { .levels = 1u, .tested = false, .ref = 0, .regions = 1u };
    int32_t first = (int32_t)(owner % BOX_SECTOR_OWNER_SECOND) - 1;
    int32_t second = (int32_t)(owner / BOX_SECTOR_OWNER_SECOND) - 1;
    const box_render_portal_region_t *a, *b;

    if (!v->region_count || !owner) {
        goto done;
    }

    a = box_gpu_portal_stencil_region(packet, v, first);
    b = box_gpu_portal_stencil_region(packet, v, second);
    result.levels = 0;

    if (a) {
        result.levels |= a->levels;
    }

    if (second < 0 && a && a->tested) {
        result.tested = true;
        result.ref = (uint32_t)a->value & BOX_RENDER_STENCIL_REGION;
        goto done;
    }

    if (second < 0) {
        result.levels &= ~result.levels + 1u;
        goto done;
    }

    if (b) {
        result.levels |= b->levels;
    }

done:
    if (v->outer && !result.tested) {
        result.tested = true;
        result.ref = (uint32_t)v->region_base;
        result.regions = (uint32_t)(v->region_end - v->region_base);
    }

    return result;
}

uint64_t box_gpu_portal_stencil_outdoors(
    const box_render_view_t *v)
{
    uint64_t result = v->sealed ? 0u : 1ull << v->region_base;

    if (v->region_count) {
        result = v->outdoor_regions;
    }

    return result;
}

box_gpu_portal_test_t* box_gpu_portal_stencil_tests(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    const box_render_view_t *v,
    const box_gpu_cull_view_t *cv)
{
    box_gpu_portal_test_t *result = NULL;
    bool below = v->height_fog.water &&
        v->camera_transform[3][1] < v->height_fog.settings.base_height;
    int32_t i;

    if ((!v->region_count && !v->outer) || !cv || !cv->draw_count) {
        goto done;
    }

    result = ecs_os_malloc_n(box_gpu_portal_test_t, cv->draw_count);
    for (i = 0; i < cv->draw_count; i ++) {
        const box_gpu_cull_draw_t *d = ecs_vec_get_t(
            &gpu->cull->draws, box_gpu_cull_draw_t, cv->first_draw + i);
        const box_render_batch_t *b = ecs_vec_get_t(
            &packet->batches, box_render_batch_t, d->batch);

        result[i] = box_gpu_portal_stencil_test(packet, v,
            b->water && below && b->sector == v->height_fog.owner ? 0 : b->sector);
    }

done:
    return result;
}

box_gpu_portal_test_t box_gpu_portal_stencil_of(
    const box_gpu_portal_test_t *tests,
    int32_t i)
{
    box_gpu_portal_test_t result = { .levels = 1u, .tested = false, .ref = 0, .regions = 1u };

    if (tests) {
        result = tests[i];
    }

    return result;
}

bool box_gpu_portal_stencil_grass(
    box_gpu_t *gpu,
    WGPURenderPassEncoder pass,
    const box_render_packet_t *packet,
    const box_render_view_t *v,
    WGPUTextureFormat format,
    int32_t phase)
{
    box_gpu_portal_test_t outdoors = box_gpu_portal_stencil_test(packet, v,
        BOX_SECTOR_OWNER_OUTDOORS);
    bool result = false;
    uint32_t i;

    for (i = 0; outdoors.levels && i < outdoors.regions; i ++) {
        if (v->region_count || v->outer) {
            wgpuRenderPassEncoderSetStencilReference(pass, outdoors.ref + i);
        }

        result = box_gpu_grass_draw(gpu, pass, packet, v, format, phase, outdoors.tested) ||
            result;
    }

    return result;
}

bool box_gpu_portal_stencil_own(
    WGPURenderPassEncoder pass,
    const box_render_view_t *v,
    int32_t *region)
{
    bool result = *region < 0;

    if (v->outer) {
        *region = result ? v->region_base : *region + 1;
        result = *region < v->region_end;
        if (result) {
            wgpuRenderPassEncoderSetStencilReference(pass, (uint32_t)*region);
        }
    } else {
        *region = 0;
    }

    return result;
}

bool box_gpu_portal_stencil_next(
    WGPURenderPassEncoder pass,
    const box_render_view_t *v,
    int32_t *region)
{
    uint64_t regions = box_gpu_portal_stencil_outdoors(v);
    bool result = false;
    int32_t r;

    for (r = *region + 1; r < 64 && !result; r ++) {
        if (regions & (1ull << r)) {
            result = true;
            *region = r;
        }
    }

    if (result) {
        wgpuRenderPassEncoderSetStencilReference(pass, (uint32_t)*region);
    }

    return result;
}

#endif
