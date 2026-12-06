/**
 * @file render/gpu_progress.c
 * @brief The startup progress pass of the webgpu backend: a panel in the middle of a target with
 * a row per task of the startup progress, its name, its units and a bar.
 *
 * The pass depends on nothing the engine loads. Its shader is built in and compiles when the
 * device is created, its pipelines are created on first use without the workers of the pipeline
 * cache, and its text is a 5x8 bitmap font whose glyphs the instances carry.
 */

#include "gpu.h"

#ifdef BOX_RENDER_WGPU

#include <math.h>
#include <stdio.h>
#include <string.h>

/** Glyphs of the font: the printable ASCII characters from the space */
#define BOX_GPU_PROGRESS_GLYPHS (95)

/** Columns of a glyph */
#define BOX_GPU_PROGRESS_GLYPH_W (5)

/** Rows of a glyph, the last one below the baseline */
#define BOX_GPU_PROGRESS_GLYPH_H (8)

/** Characters of a line of the panel */
#define BOX_GPU_PROGRESS_COLUMNS (36)

/** Points of a pixel of the font */
#define BOX_GPU_PROGRESS_POINTS (2.0f)

/** Points of the height of a bar */
#define BOX_GPU_PROGRESS_BAR (3.0f)

/** Vertices of an instance, the two triangles of its rectangle */
#define BOX_GPU_PROGRESS_VERTICES (6)

/** Bytes of the smallest instance buffer */
#define BOX_GPU_PROGRESS_BUFFER_MIN ((uint64_t)16 * 1024)

/** Title of the panel */
#define BOX_GPU_PROGRESS_TITLE "Starting"

/** Color of the panel, 0xRRGGBB in sRGB */
#define BOX_GPU_PROGRESS_BACKGROUND (0x1c1d21)

/** Color of the border of the panel and the track of the bars */
#define BOX_GPU_PROGRESS_BORDER (0x3b3d44)

/** Color of the title and the names of the blocking tasks */
#define BOX_GPU_PROGRESS_TEXT (0xe8e8ea)

/** Color of the names of the other tasks and of the units */
#define BOX_GPU_PROGRESS_MUTED (0x8c8f98)

/** Color of the part of a bar that is done */
#define BOX_GPU_PROGRESS_ACCENT (0x4c8dff)

/** Columns of the glyphs of the font from the space to the tilde, bit 0 the top row and bit 7
 * the row of the descenders */
static const uint8_t box_gpu_progress_font[BOX_GPU_PROGRESS_GLYPHS][BOX_GPU_PROGRESS_GLYPH_W] = {
    {0x00, 0x00, 0x00, 0x00, 0x00}, {0x00, 0x00, 0x5f, 0x00, 0x00},
    {0x00, 0x07, 0x00, 0x07, 0x00}, {0x14, 0x7f, 0x14, 0x7f, 0x14},
    {0x24, 0x2a, 0x7f, 0x2a, 0x12}, {0x23, 0x13, 0x08, 0x64, 0x62},
    {0x36, 0x49, 0x55, 0x22, 0x50}, {0x00, 0x05, 0x03, 0x00, 0x00},
    {0x00, 0x1c, 0x22, 0x41, 0x00}, {0x00, 0x41, 0x22, 0x1c, 0x00},
    {0x14, 0x08, 0x3e, 0x08, 0x14}, {0x08, 0x08, 0x3e, 0x08, 0x08},
    {0x00, 0x50, 0x30, 0x00, 0x00}, {0x08, 0x08, 0x08, 0x08, 0x08},
    {0x00, 0x60, 0x60, 0x00, 0x00}, {0x20, 0x10, 0x08, 0x04, 0x02},
    {0x3e, 0x51, 0x49, 0x45, 0x3e}, {0x00, 0x42, 0x7f, 0x40, 0x00},
    {0x42, 0x61, 0x51, 0x49, 0x46}, {0x21, 0x41, 0x45, 0x4b, 0x31},
    {0x18, 0x14, 0x12, 0x7f, 0x10}, {0x27, 0x45, 0x45, 0x45, 0x39},
    {0x3c, 0x4a, 0x49, 0x49, 0x30}, {0x01, 0x71, 0x09, 0x05, 0x03},
    {0x36, 0x49, 0x49, 0x49, 0x36}, {0x06, 0x49, 0x49, 0x29, 0x1e},
    {0x00, 0x36, 0x36, 0x00, 0x00}, {0x00, 0x56, 0x36, 0x00, 0x00},
    {0x08, 0x14, 0x22, 0x41, 0x00}, {0x14, 0x14, 0x14, 0x14, 0x14},
    {0x00, 0x41, 0x22, 0x14, 0x08}, {0x02, 0x01, 0x51, 0x09, 0x06},
    {0x32, 0x49, 0x79, 0x41, 0x3e}, {0x7e, 0x11, 0x11, 0x11, 0x7e},
    {0x7f, 0x49, 0x49, 0x49, 0x36}, {0x3e, 0x41, 0x41, 0x41, 0x22},
    {0x7f, 0x41, 0x41, 0x22, 0x1c}, {0x7f, 0x49, 0x49, 0x49, 0x41},
    {0x7f, 0x09, 0x09, 0x09, 0x01}, {0x3e, 0x41, 0x49, 0x49, 0x7a},
    {0x7f, 0x08, 0x08, 0x08, 0x7f}, {0x00, 0x41, 0x7f, 0x41, 0x00},
    {0x20, 0x40, 0x41, 0x3f, 0x01}, {0x7f, 0x08, 0x14, 0x22, 0x41},
    {0x7f, 0x40, 0x40, 0x40, 0x40}, {0x7f, 0x02, 0x0c, 0x02, 0x7f},
    {0x7f, 0x04, 0x08, 0x10, 0x7f}, {0x3e, 0x41, 0x41, 0x41, 0x3e},
    {0x7f, 0x09, 0x09, 0x09, 0x06}, {0x3e, 0x41, 0x51, 0x21, 0x5e},
    {0x7f, 0x09, 0x19, 0x29, 0x46}, {0x46, 0x49, 0x49, 0x49, 0x31},
    {0x01, 0x01, 0x7f, 0x01, 0x01}, {0x3f, 0x40, 0x40, 0x40, 0x3f},
    {0x1f, 0x20, 0x40, 0x20, 0x1f}, {0x3f, 0x40, 0x38, 0x40, 0x3f},
    {0x63, 0x14, 0x08, 0x14, 0x63}, {0x07, 0x08, 0x70, 0x08, 0x07},
    {0x61, 0x51, 0x49, 0x45, 0x43}, {0x00, 0x7f, 0x41, 0x41, 0x00},
    {0x02, 0x04, 0x08, 0x10, 0x20}, {0x00, 0x41, 0x41, 0x7f, 0x00},
    {0x04, 0x02, 0x01, 0x02, 0x04}, {0x40, 0x40, 0x40, 0x40, 0x40},
    {0x00, 0x01, 0x02, 0x04, 0x00}, {0x20, 0x54, 0x54, 0x54, 0x78},
    {0x7f, 0x48, 0x44, 0x44, 0x38}, {0x38, 0x44, 0x44, 0x44, 0x20},
    {0x38, 0x44, 0x44, 0x48, 0x7f}, {0x38, 0x54, 0x54, 0x54, 0x18},
    {0x08, 0x7e, 0x09, 0x01, 0x02}, {0x18, 0xa4, 0xa4, 0xa4, 0x7c},
    {0x7f, 0x08, 0x04, 0x04, 0x78}, {0x00, 0x44, 0x7d, 0x40, 0x00},
    {0x40, 0x80, 0x84, 0x7d, 0x00}, {0x7f, 0x10, 0x28, 0x44, 0x00},
    {0x00, 0x41, 0x7f, 0x40, 0x00}, {0x7c, 0x04, 0x18, 0x04, 0x78},
    {0x7c, 0x08, 0x04, 0x04, 0x78}, {0x38, 0x44, 0x44, 0x44, 0x38},
    {0xfc, 0x24, 0x24, 0x24, 0x18}, {0x18, 0x24, 0x24, 0x24, 0xfc},
    {0x7c, 0x08, 0x04, 0x04, 0x08}, {0x48, 0x54, 0x54, 0x54, 0x20},
    {0x04, 0x3f, 0x44, 0x40, 0x20}, {0x3c, 0x40, 0x40, 0x20, 0x7c},
    {0x1c, 0x20, 0x40, 0x20, 0x1c}, {0x3c, 0x40, 0x30, 0x40, 0x3c},
    {0x44, 0x28, 0x10, 0x28, 0x44}, {0x1c, 0xa0, 0xa0, 0xa0, 0x7c},
    {0x44, 0x64, 0x54, 0x4c, 0x44}, {0x00, 0x08, 0x36, 0x41, 0x00},
    {0x00, 0x00, 0x7f, 0x00, 0x00}, {0x00, 0x41, 0x36, 0x08, 0x00},
    {0x08, 0x04, 0x08, 0x10, 0x08}
};

/** The shader of the pass: a rectangle per instance, filled or masked by the bits of a glyph */
static const char *box_gpu_progress_code =
    "struct Out {\n"
    "    @builtin(position) position: vec4f,\n"
    "    @location(0) uv: vec2f,\n"
    "    @location(1) color: vec4f,\n"
    "    @location(2) @interpolate(flat) glyph: vec2u,\n"
    "    @location(3) @interpolate(flat) kind: u32,\n"
    "};\n"
    "\n"
    "@vertex fn vs_main(\n"
    "    @builtin(vertex_index) vertex: u32,\n"
    "    @location(0) rect: vec4f,\n"
    "    @location(1) color: vec4f,\n"
    "    @location(2) glyph: vec2u,\n"
    "    @location(3) kind: u32) -> Out\n"
    "{\n"
    "    var corners = array<vec2f, 6>(vec2f(0.0, 0.0), vec2f(1.0, 0.0), vec2f(0.0, 1.0),\n"
    "        vec2f(0.0, 1.0), vec2f(1.0, 0.0), vec2f(1.0, 1.0));\n"
    "    let corner = corners[vertex];\n"
    "    var out: Out;\n"
    "    out.position = vec4f(mix(rect.xy, rect.zw, corner), 0.0, 1.0);\n"
    "    out.uv = corner;\n"
    "    out.color = color;\n"
    "    out.glyph = glyph;\n"
    "    out.kind = kind;\n"
    "    return out;\n"
    "}\n"
    "\n"
    "@fragment fn fs_main(in: Out) -> @location(0) vec4f {\n"
    "    if (in.kind == 1u) {\n"
    "        let column = min(u32(in.uv.x * 5.0), 4u);\n"
    "        let row = min(u32(in.uv.y * 8.0), 7u);\n"
    "        var bits = in.glyph.y >> row;\n"
    "        if (column < 4u) {\n"
    "            bits = in.glyph.x >> (column * 8u + row);\n"
    "        }\n"
    "        if ((bits & 1u) == 0u) {\n"
    "            discard;\n"
    "        }\n"
    "    }\n"
    "    return in.color;\n"
    "}\n";

/** What an instance of the pass draws */
typedef enum box_gpu_progress_kind_t {
    BOX_GPU_PROGRESS_FILL,          /**< The whole rectangle */
    BOX_GPU_PROGRESS_GLYPH          /**< The pixels of a glyph in the rectangle */
} box_gpu_progress_kind_t;

/** An instance of the pass, the layout of its vertex buffer */
typedef struct box_gpu_progress_quad_t {
    float rect[4];                  /**< Left, top, right and bottom in clip space */
    float color[4];                 /**< Color the format of the image stores */
    uint32_t glyph[2];              /**< Columns 0 to 3 of the glyph a byte each, column 4 */
    uint32_t kind;                  /**< box_gpu_progress_kind_t */
    uint32_t pad;                   /**< Padding to 16 bytes */
} box_gpu_progress_quad_t;

/** A pipeline of the pass for a color format */
typedef struct box_gpu_progress_pipeline_t {
    WGPUTextureFormat format;       /**< The format */
    WGPURenderPipeline pipeline;    /**< The pipeline, NULL when it could not be created */
} box_gpu_progress_pipeline_t;

/** Layout of the panel on an image, in pixels */
typedef struct box_gpu_progress_layout_t {
    float width;                    /**< Width of the image */
    float height;                   /**< Height of the image */
    float unit;                     /**< Pixels of a pixel of the font */
    float bar;                      /**< Height of a bar */
    float line;                     /**< Height of a line of text */
    float gap;                      /**< Space between the rows */
    float pad;                      /**< Space between the border and the rows */
    float content;                  /**< Width of the rows */
    bool srgb;                      /**< The image encodes sRGB, its colors are linear */
} box_gpu_progress_layout_t;

/** State of the pass */
typedef struct box_gpu_progress_t {
    WGPUShaderModule module;        /**< The shader */
    WGPUPipelineLayout layout;      /**< Pipeline layout without bind groups */
    ecs_vec_t pipelines;            /**< box_gpu_progress_pipeline_t, one per format */
    ecs_vec_t quads;                /**< box_gpu_progress_quad_t of the draw */
    WGPUBuffer buffer;              /**< Vertex buffer of the instances */
    uint64_t buffer_size;           /**< Bytes of the buffer */
} box_gpu_progress_t;

void box_gpu_progress_init(
    box_gpu_t *gpu)
{
    box_gpu_progress_t *p = ecs_os_calloc_t(box_gpu_progress_t);
    char *salted = box_gpu_shader_salt_code(gpu, box_gpu_progress_code);
    WGPUShaderSourceWGSL wgsl = {
        .chain = { .sType = WGPUSType_ShaderSourceWGSL },
        .code = { .data = salted ? salted : box_gpu_progress_code, .length = WGPU_STRLEN }
    };
    WGPUShaderModuleDescriptor desc = {
        .nextInChain = &wgsl.chain,
        .label = { .data = "progress", .length = WGPU_STRLEN }
    };
    WGPUPipelineLayoutDescriptor layout = { .bindGroupLayoutCount = 0 };
    ecs_vec_init_t(NULL, &p->pipelines, box_gpu_progress_pipeline_t, 0);
    ecs_vec_init_t(NULL, &p->quads, box_gpu_progress_quad_t, 0);
    p->module = wgpuDeviceCreateShaderModule(gpu->device, &desc);
    ecs_os_free(salted);
    p->layout = wgpuDeviceCreatePipelineLayout(gpu->device, &layout);
    gpu->progress = p;
}

/** Create the pipeline of the pass for a color format.
 *
 * @param gpu The backend
 * @param p The pass
 * @param format The format
 * @return The pipeline, NULL when it could not be created
 */
static WGPURenderPipeline box_gpu_progress_create(
    box_gpu_t *gpu,
    box_gpu_progress_t *p,
    WGPUTextureFormat format)
{
    WGPUVertexAttribute attributes[4] = {
        { .format = WGPUVertexFormat_Float32x4, .offset = 0, .shaderLocation = 0 },
        { .format = WGPUVertexFormat_Float32x4, .offset = 16, .shaderLocation = 1 },
        { .format = WGPUVertexFormat_Uint32x2, .offset = 32, .shaderLocation = 2 },
        { .format = WGPUVertexFormat_Uint32, .offset = 40, .shaderLocation = 3 }
    };
    WGPUVertexBufferLayout buffer = {
        .stepMode = WGPUVertexStepMode_Instance,
        .arrayStride = sizeof(box_gpu_progress_quad_t),
        .attributeCount = 4,
        .attributes = attributes
    };
    WGPUColorTargetState target = {
        .format = format,
        .writeMask = WGPUColorWriteMask_All
    };
    const char *salt = gpu->shader_salt ? gpu->shader_salt : "";
    char *vs = flecs_asprintf("vs_main%s", salt);
    char *fs = flecs_asprintf("fs_main%s", salt);
    WGPUFragmentState fragment = {
        .module = p->module,
        .entryPoint = { .data = fs, .length = WGPU_STRLEN },
        .targetCount = 1,
        .targets = &target
    };
    WGPURenderPipelineDescriptor desc = {
        .label = { .data = "progress", .length = WGPU_STRLEN },
        .layout = p->layout,
        .vertex = {
            .module = p->module,
            .entryPoint = { .data = vs, .length = WGPU_STRLEN },
            .bufferCount = 1,
            .buffers = &buffer
        },
        .primitive = {
            .topology = WGPUPrimitiveTopology_TriangleList,
            .cullMode = WGPUCullMode_None
        },
        .multisample = { .count = 1, .mask = 0xFFFFFFFF },
        .fragment = &fragment
    };
    WGPURenderPipeline result = NULL;
    if (p->module && p->layout) {
        result = wgpuDeviceCreateRenderPipeline(gpu->device, &desc);
    }

    ecs_os_free(vs);
    ecs_os_free(fs);

    return result;
}

/** Get the pipeline of the pass for a color format, created on its first use.
 *
 * @param gpu The backend
 * @param p The pass
 * @param format The format
 * @return The pipeline, NULL when it could not be created
 */
static WGPURenderPipeline box_gpu_progress_pipeline(
    box_gpu_t *gpu,
    box_gpu_progress_t *p,
    WGPUTextureFormat format)
{
    box_gpu_progress_pipeline_t *pipelines = ecs_vec_first(&p->pipelines);
    int32_t i, count = ecs_vec_count(&p->pipelines);
    WGPURenderPipeline result = NULL;
    for (i = 0; i < count; i ++) {
        if (pipelines[i].format == format) {
            result = pipelines[i].pipeline;
            goto done;
        }
    }

    result = box_gpu_progress_create(gpu, p, format);
    *ecs_vec_append_t(NULL, &p->pipelines, box_gpu_progress_pipeline_t) =
        (box_gpu_progress_pipeline_t){ .format = format, .pipeline = result };
done:
    return result;
}

/** Check whether a color format encodes sRGB, so that the colors written to it are linear.
 *
 * @param format The format
 * @return Whether it is an sRGB format
 */
static bool box_gpu_progress_srgb(
    WGPUTextureFormat format)
{
    return format == WGPUTextureFormat_BGRA8UnormSrgb ||
        format == WGPUTextureFormat_RGBA8UnormSrgb;
}

/** Append a rectangle of the panel.
 *
 * @param p The pass
 * @param l The layout
 * @param x Left in pixels
 * @param y Top in pixels
 * @param w Width in pixels
 * @param h Height in pixels
 * @param rgb Color as 0xRRGGBB in sRGB
 * @return The instance, to make it a glyph
 */
static box_gpu_progress_quad_t* box_gpu_progress_rect(
    box_gpu_progress_t *p,
    const box_gpu_progress_layout_t *l,
    float x,
    float y,
    float w,
    float h,
    uint32_t rgb)
{
    box_gpu_progress_quad_t *q = ecs_vec_append_t(NULL, &p->quads, box_gpu_progress_quad_t);
    uint8_t c[3] = { (uint8_t)(rgb >> 16), (uint8_t)(rgb >> 8), (uint8_t)rgb };
    int32_t i;
    *q = (box_gpu_progress_quad_t){
        .rect = {
            x / l->width * 2.0f - 1.0f,
            1.0f - y / l->height * 2.0f,
            (x + w) / l->width * 2.0f - 1.0f,
            1.0f - (y + h) / l->height * 2.0f
        },
        .color = { 0, 0, 0, 1 },
        .kind = BOX_GPU_PROGRESS_FILL
    };
    for (i = 0; i < 3; i ++) {
        q->color[i] = l->srgb ? box_srgb8_to_linear(c[i]) : (float)c[i] / 255.0f;
    }

    return q;
}

/** Append the glyphs of a text of the panel; characters outside printable ASCII draw as '?'.
 *
 * @param p The pass
 * @param l The layout
 * @param x Left of the first character in pixels
 * @param y Top of the line in pixels
 * @param text The text
 * @param len Characters to draw
 * @param rgb Color as 0xRRGGBB in sRGB
 */
static void box_gpu_progress_text(
    box_gpu_progress_t *p,
    const box_gpu_progress_layout_t *l,
    float x,
    float y,
    const char *text,
    int32_t len,
    uint32_t rgb)
{
    float top = y + (l->line - BOX_GPU_PROGRESS_GLYPH_H * l->unit) / 2;
    float advance = (BOX_GPU_PROGRESS_GLYPH_W + 1) * l->unit;
    int32_t i;
    for (i = 0; i < len; i ++) {
        unsigned char ch = (unsigned char)text[i];
        int32_t glyph = ch >= 32 && ch < 127 ? ch - 32 : '?' - 32;
        const uint8_t *col = box_gpu_progress_font[glyph];
        if (ch == ' ') {
            continue;
        }

        box_gpu_progress_quad_t *q = box_gpu_progress_rect(p, l, x + advance * (float)i, top,
            BOX_GPU_PROGRESS_GLYPH_W * l->unit, BOX_GPU_PROGRESS_GLYPH_H * l->unit, rgb);
        q->kind = BOX_GPU_PROGRESS_GLYPH;
        q->glyph[0] = (uint32_t)col[0] | ((uint32_t)col[1] << 8) | ((uint32_t)col[2] << 16) |
            ((uint32_t)col[3] << 24);
        q->glyph[1] = col[4];
    }
}

/** Append the row of a task: its name, its units when its total is known and its bar.
 *
 * @param p The pass
 * @param l The layout
 * @param x Left of the row in pixels
 * @param y Top of the row in pixels
 * @param task The task
 */
static void box_gpu_progress_task(
    box_gpu_progress_t *p,
    const box_gpu_progress_layout_t *l,
    float x,
    float y,
    const box_render_progress_t *task)
{
    char units[32] = "";
    int32_t name, count = 0;
    float advance = (BOX_GPU_PROGRESS_GLYPH_W + 1) * l->unit;
    float frac = 0;
    if (task->total > 0) {
        count = snprintf(units, sizeof(units), "%d / %d", task->done, task->total);
        count = count > 0 && count < ECS_SIZEOF(units) ? count : 0;
        frac = (float)task->done / (float)task->total;
        frac = frac < 0 ? 0 : frac > 1 ? 1 : frac;
    }

    name = (int32_t)strnlen(task->name, BOX_RENDER_PROGRESS_NAME);
    if (name > BOX_GPU_PROGRESS_COLUMNS - count - 1) {
        name = BOX_GPU_PROGRESS_COLUMNS - count - 1;
    }

    box_gpu_progress_text(p, l, x, y, task->name, name,
        task->blocking ? BOX_GPU_PROGRESS_TEXT : BOX_GPU_PROGRESS_MUTED);
    box_gpu_progress_text(p, l, x + l->content + l->unit - advance * (float)count, y, units,
        count, BOX_GPU_PROGRESS_MUTED);
    y += l->line + l->unit;
    box_gpu_progress_rect(p, l, x, y, l->content, l->bar, BOX_GPU_PROGRESS_BORDER);
    box_gpu_progress_rect(p, l, x, y, roundf(l->content * frac), l->bar,
        BOX_GPU_PROGRESS_ACCENT);
}

/** Lay out the panel on an image and append its instances.
 *
 * @param p The pass
 * @param packet The packet with the tasks
 * @param desc Size of the target in pixels and points
 * @param format Format of the image
 */
static void box_gpu_progress_build(
    box_gpu_progress_t *p,
    const box_render_packet_t *packet,
    const box_render_target_desc_t *desc,
    WGPUTextureFormat format)
{
    const box_render_progress_t *tasks = ecs_vec_first(&packet->progress);
    int32_t i, count = ecs_vec_count(&packet->progress);
    float scale = desc->point_width > 0 ? (float)desc->width / (float)desc->point_width : 1;
    float unit = roundf(BOX_GPU_PROGRESS_POINTS * scale);
    box_gpu_progress_layout_t l = {
        .width = (float)desc->width,
        .height = (float)desc->height,
        .unit = unit < 1 ? 1 : unit,
        .srgb = box_gpu_progress_srgb(format)
    };
    float border = roundf(scale) < 1 ? 1 : roundf(scale);
    float w, h, x, y;
    ecs_vec_clear(&p->quads);
    l.bar = roundf(BOX_GPU_PROGRESS_BAR * scale) < 1 ? 1 : roundf(BOX_GPU_PROGRESS_BAR * scale);
    l.line = (BOX_GPU_PROGRESS_GLYPH_H + 2) * l.unit;
    l.gap = 4 * l.unit;
    l.pad = 8 * l.unit;
    l.content = (BOX_GPU_PROGRESS_COLUMNS * (BOX_GPU_PROGRESS_GLYPH_W + 1) - 1) * l.unit;
    w = l.content + 2 * l.pad;
    h = 2 * l.pad + l.line + (float)count * (l.gap + l.line + l.unit + l.bar);
    x = floorf((l.width - w) / 2);
    y = floorf((l.height - h) / 2);
    y = y < 0 ? 0 : y;
    box_gpu_progress_rect(p, &l, x, y, w, h, BOX_GPU_PROGRESS_BORDER);
    box_gpu_progress_rect(p, &l, x + border, y + border, w - 2 * border, h - 2 * border,
        BOX_GPU_PROGRESS_BACKGROUND);
    x += l.pad;
    y += l.pad;
    box_gpu_progress_text(p, &l, x, y, BOX_GPU_PROGRESS_TITLE,
        ecs_os_strlen(BOX_GPU_PROGRESS_TITLE), BOX_GPU_PROGRESS_TEXT);
    y += l.line;
    for (i = 0; i < count; i ++) {
        y += l.gap;
        box_gpu_progress_task(p, &l, x, y, &tasks[i]);
        y += l.line + l.unit + l.bar;
    }
}

/** Upload the instances of the panel and record the pass that draws them over an image.
 *
 * @param gpu The backend
 * @param p The pass, with the instances of the panel
 * @param pipeline The pipeline of the format of the image
 * @param encoder The encoder of the frame
 * @param view The image
 */
static void box_gpu_progress_record(
    box_gpu_t *gpu,
    box_gpu_progress_t *p,
    WGPURenderPipeline pipeline,
    WGPUCommandEncoder encoder,
    WGPUTextureView view)
{
    int32_t count = ecs_vec_count(&p->quads);
    uint64_t size = (uint64_t)count * sizeof(box_gpu_progress_quad_t);
    WGPURenderPassColorAttachment attachment = {
        .view = view,
        .depthSlice = WGPU_DEPTH_SLICE_UNDEFINED,
        .loadOp = WGPULoadOp_Load,
        .storeOp = WGPUStoreOp_Store
    };
    WGPURenderPassDescriptor desc = {
        .colorAttachmentCount = 1,
        .colorAttachments = &attachment
    };
    WGPURenderPassEncoder pass;
    box_gpu_buffer_reserve(gpu, &p->buffer, &p->buffer_size, size, WGPUBufferUsage_Vertex,
        BOX_GPU_PROGRESS_BUFFER_MIN);
    wgpuQueueWriteBuffer(gpu->queue, p->buffer, 0, ecs_vec_first(&p->quads), (size_t)size);
    pass = box_gpu_render_pass(gpu, encoder, &desc, "progress");
    box_gpu_pass_bind_pipeline(pass, pipeline);
    wgpuRenderPassEncoderSetVertexBuffer(pass, 0, p->buffer, 0, size);
    box_gpu_pass_draw(pass, BOX_GPU_PROGRESS_VERTICES, (uint32_t)count, 0, 0);
    wgpuRenderPassEncoderEnd(pass);
    wgpuRenderPassEncoderRelease(pass);
}

void box_gpu_progress_draw(
    box_gpu_t *gpu,
    const box_render_packet_t *packet,
    const box_render_target_desc_t *desc,
    WGPUTextureFormat format,
    WGPUCommandEncoder encoder,
    WGPUTextureView view)
{
    box_gpu_progress_t *p = gpu->progress;
    WGPURenderPipeline pipeline;
    if (!p || !packet->startup || desc->width <= 0 || desc->height <= 0) {
        goto done;
    }

    pipeline = box_gpu_progress_pipeline(gpu, p, format);
    if (!pipeline) {
        goto done;
    }

    box_gpu_progress_build(p, packet, desc, format);
    box_gpu_progress_record(gpu, p, pipeline, encoder, view);
done:
    return;
}

void box_gpu_progress_fini(
    box_gpu_t *gpu)
{
    box_gpu_progress_t *p = gpu->progress;
    box_gpu_progress_pipeline_t *pipelines;
    int32_t i;
    if (!p) {
        goto done;
    }

    pipelines = ecs_vec_first(&p->pipelines);
    for (i = 0; i < ecs_vec_count(&p->pipelines); i ++) {
        BOX_GPU_RELEASE(pipelines[i].pipeline, wgpuRenderPipelineRelease);
    }

    ecs_vec_fini_t(NULL, &p->pipelines, box_gpu_progress_pipeline_t);
    ecs_vec_fini_t(NULL, &p->quads, box_gpu_progress_quad_t);
    BOX_GPU_RELEASE(p->buffer, wgpuBufferRelease);
    BOX_GPU_RELEASE(p->layout, wgpuPipelineLayoutRelease);
    BOX_GPU_RELEASE(p->module, wgpuShaderModuleRelease);
    ecs_os_free(p);
    gpu->progress = NULL;
done:
    return;
}

#endif
