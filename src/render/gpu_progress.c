/**
 * @file render/gpu_progress.c
 * @brief The startup progress pass of the webgpu backend: a panel in the middle of a target with
 * a bouncing box and a row per task of the startup progress, its name, its units and a bar.
 *
 * The pass depends on nothing the engine loads. Its shader is built in and compiles when the
 * device is created, its pipelines are created on first use without the workers of the pipeline
 * cache, and its text is a stroke font whose round capped lines the shader draws smooth.
 */

#include "gpu.h"

#ifdef BOX_RENDER_WGPU

#include <math.h>
#include <stdio.h>
#include <string.h>

/** Glyphs of the font: the printable ASCII characters from the space */
#define BOX_GPU_PROGRESS_GLYPHS (95)

/** Units of the font from the top of a capital to the baseline */
#define BOX_GPU_PROGRESS_CAP (10.0f)

/** Units of the font added to the advance of every glyph */
#define BOX_GPU_PROGRESS_TRACKING (0.35f)

/** Degrees of the arc a line of a glyph follows at most */
#define BOX_GPU_PROGRESS_ARC_STEP (12.0f)

/** Vertices of an instance, the two triangles of its rectangle */
#define BOX_GPU_PROGRESS_VERTICES (6)

/** Bytes of the smallest instance buffer */
#define BOX_GPU_PROGRESS_BUFFER_MIN ((uint64_t)32 * 1024)

/** Title of the panel */
#define BOX_GPU_PROGRESS_TITLE "Loading"

/** Text that ends a task name cut to fit its row */
#define BOX_GPU_PROGRESS_ELLIPSIS "..."

/** Points of the width of the panel */
#define BOX_GPU_PROGRESS_WIDTH (420.0f)

/** Points between the edge of the panel and its contents */
#define BOX_GPU_PROGRESS_PAD (22.0f)

/** Points of the radius of the corners of the panel */
#define BOX_GPU_PROGRESS_RADIUS (14.0f)

/** Points of the column left of the text in which the box bounces */
#define BOX_GPU_PROGRESS_STAGE (52.0f)

/** Points of the smallest height of the panel, which the bounce of the box needs */
#define BOX_GPU_PROGRESS_STAGE_HEIGHT (84.0f)

/** Points of a unit of the font of the title */
#define BOX_GPU_PROGRESS_TITLE_SIZE (1.2f)

/** Points of a unit of the font of the tasks */
#define BOX_GPU_PROGRESS_TEXT_SIZE (0.86f)

/** Units of the font of the title in the radius of its lines */
#define BOX_GPU_PROGRESS_TITLE_WEIGHT (0.78f)

/** Units of the font of the tasks in the radius of its lines */
#define BOX_GPU_PROGRESS_TEXT_WEIGHT (0.66f)

/** Points between the baseline of the title and the first task */
#define BOX_GPU_PROGRESS_TITLE_GAP (16.0f)

/** Points between the baseline of the name of a task and its bar */
#define BOX_GPU_PROGRESS_BAR_GAP (7.0f)

/** Points of the height of a bar */
#define BOX_GPU_PROGRESS_BAR (4.0f)

/** Points between the bar of a task and the name of the next */
#define BOX_GPU_PROGRESS_ROW_GAP (13.0f)

/** Points of the side of the box */
#define BOX_GPU_PROGRESS_BOX (18.0f)

/** Points of the radius of the corners of the box */
#define BOX_GPU_PROGRESS_BOX_RADIUS (4.0f)

/** Points the box jumps */
#define BOX_GPU_PROGRESS_JUMP (26.0f)

/** Seconds of a bounce of the box */
#define BOX_GPU_PROGRESS_BOUNCE (0.9)

/** Part of a bounce the box squashes on the ground */
#define BOX_GPU_PROGRESS_GROUND (0.18f)

/** Part of its side the box squashes at most */
#define BOX_GPU_PROGRESS_SQUASH (0.28f)

/** Seconds a bar of a task without a total takes to sweep its track */
#define BOX_GPU_PROGRESS_SWEEP (1.4)

/** Part of its track the sweep of a bar without a total covers */
#define BOX_GPU_PROGRESS_SWEEP_WIDTH (0.3f)

/** Color of the panel, 0xRRGGBB in sRGB */
#define BOX_GPU_PROGRESS_BACKGROUND (0x16171b)

/** Color of the title */
#define BOX_GPU_PROGRESS_TITLE_COLOR (0xf4f5f7)

/** Color of the names of the blocking tasks */
#define BOX_GPU_PROGRESS_TEXT (0xc8cad1)

/** Color of the names of the other tasks and of the units */
#define BOX_GPU_PROGRESS_MUTED (0x7c808b)

/** Color of the box and of the part of a bar that is done */
#define BOX_GPU_PROGRESS_ACCENT (0x42b983)

/** Color of the border of the panel */
#define BOX_GPU_PROGRESS_BORDER (0x30323a)

/** Color of the track of the bars */
#define BOX_GPU_PROGRESS_TRACK (0x2a2c33)

/** A glyph of the font.
 *
 * Its path is a list of commands on a grid with the top of a capital at 0 and the baseline at
 * 10: M x y moves the pen, L x y draws a line to a point, A cx cy rx ry a0 a1 draws an arc of an
 * ellipse from degree a0 to a1, counterclockwise from the right when a1 is larger.
 */
typedef struct box_gpu_progress_glyph_t {
    float advance;                  /**< Units from the left of the glyph to the next */
    const char *path;               /**< The lines of the glyph */
} box_gpu_progress_glyph_t;

/** Glyphs of the font from the space to the tilde */
static const box_gpu_progress_glyph_t box_gpu_progress_font[BOX_GPU_PROGRESS_GLYPHS] = {
    {3.2f, ""},
    {2.8f, "M1.4 0L1.4 6.8M1.4 9.9L1.4 10"},
    {4.8f, "M1.4 0L1.4 3M3.4 0L3.4 3"},
    {8.6f, "M3.2 0L2.2 10M6.6 0L5.6 10M1.2 3.4L7.8 3.4M0.8 6.6L7.4 6.6"},
    {8.6f, "A4.3 3.2 2.8 2 25 270A4.3 6.8 3 1.6 90 -155M4.3 -0.2L4.3 10.2"},
    {10.0f, "A2.7 2.4 1.6 2.1 0 360A7.3 7.6 1.6 2.1 0 360M7.9 0L2.1 10"},
    {9.6f, "A4 2.4 2 2.4 -45 225M2.6 4.1L8.6 10M5.4 4.1L2.2 6.6A4.4 7.6 3 2.4 150 380L7.6 5.6"},
    {2.8f, "M1.4 0L1.4 3"},
    {4.4f, "A4.9 5 3.1 6.6 118 242"},
    {4.4f, "A-0.5 5 3.1 6.6 62 -62"},
    {6.8f, "M3.4 0.4L3.4 5M1.4 1.5L5.4 3.9M5.4 1.5L1.4 3.9"},
    {8.6f, "M4.3 3L4.3 9M1.3 6L7.3 6"},
    {3.0f, "M1.6 9.8L0.9 11.8"},
    {6.0f, "M1.3 6.4L4.7 6.4"},
    {2.8f, "M1.4 9.9L1.4 10"},
    {6.6f, "M5.6 -0.5L1 10.5"},
    {8.6f, "A4.3 5 3.1 5 0 360"},
    {8.6f, "M2.5 2.2L5 0L5 10"},
    {8.6f, "A4.3 3.1 3 3.1 160 -30L1.3 10L7.4 10"},
    {8.6f, "A4.2 2.55 2.8 2.55 150 -90M3.4 5.1L4.2 5.1A4.2 7.55 3.1 2.45 90 -150"},
    {8.6f, "M6 10L6 0L1.2 7L7.6 7"},
    {8.6f, "M7 0L2 0L1.7 4.8A4.3 6.7 3.1 3.3 145 -150"},
    {8.6f, "A4.3 6.8 3.1 3.2 0 360A5.6 6.8 4.4 6.8 180 75"},
    {8.6f, "M1.2 0L7.4 0L3 10"},
    {8.6f, "A4.3 2.5 2.6 2.5 0 360A4.3 7.5 3 2.5 0 360"},
    {8.6f, "A4.3 3.2 3.1 3.2 0 360A3 3.2 4.4 6.8 0 -105"},
    {2.8f, "M1.4 3.6L1.4 3.7M1.4 9.9L1.4 10"},
    {3.0f, "M1.6 3.6L1.6 3.7M1.6 9.8L0.9 11.8"},
    {8.6f, "M7 3L1.6 6L7 9"},
    {8.6f, "M1.3 4.6L7.3 4.6M1.3 7.4L7.3 7.4"},
    {8.6f, "M1.6 3L7 6L1.6 9"},
    {7.4f, "A3.8 2.6 2.6 2.6 160 -60L3.8 6.4L3.8 7M3.8 9.9L3.8 10"},
    {12.0f, "A6 5.6 1.9 2.2 0 360M7.9 3.4L7.9 7A9.2 7 1.3 1.3 180 360L10.6 5.6"
        "A6 5.6 4.6 5 0 300"},
    {9.0f, "M1 10L4.5 0L8 10M2.3 6.6L6.7 6.6"},
    {8.8f, "M1.4 0L1.4 10M1.4 0L4.6 0A4.6 2.5 2.4 2.5 90 -90L1.4 5M1.4 5L5 5"
        "A5 7.5 2.6 2.5 90 -90L1.4 10"},
    {9.6f, "A5.3 5 4.1 5 45 315"},
    {9.6f, "M1.4 0L1.4 10L4 10A4 5 4.2 5 -90 90L1.4 0"},
    {8.2f, "M7 0L1.4 0L1.4 10L7 10M1.4 5L6.2 5"},
    {7.8f, "M7 0L1.4 0L1.4 10M1.4 5L6.2 5"},
    {10.6f, "A5.3 5 4.1 5 45 360L5.8 5"},
    {9.4f, "M1.4 0L1.4 10M8 0L8 10M1.4 5L8 5"},
    {2.8f, "M1.4 0L1.4 10"},
    {7.4f, "M6 0L6 7A3.6 7 2.4 3 0 -165"},
    {8.8f, "M1.4 0L1.4 10M7.8 0L1.4 6.4M3.7 4.2L8 10"},
    {7.6f, "M1.4 0L1.4 10L7 10"},
    {11.2f, "M1.4 10L1.4 0L5.6 7.6L9.8 0L9.8 10"},
    {9.4f, "M1.4 10L1.4 0L8 10L8 0"},
    {10.8f, "A5.4 5 4.2 5 0 360"},
    {8.8f, "M1.4 10L1.4 0L4.6 0A4.6 2.8 2.9 2.8 90 -90L1.4 5.6"},
    {10.8f, "A5.4 5 4.2 5 0 360M6.8 7.2L9.8 10.6"},
    {9.0f, "M1.4 10L1.4 0L4.6 0A4.6 2.8 2.9 2.8 90 -90L1.4 5.6M4.8 5.6L7.9 10"},
    {9.0f, "A4.6 2.5 3 2.5 25 270A4.6 7.5 3.2 2.5 90 -155"},
    {9.0f, "M0.9 0L8.1 0M4.5 0L4.5 10"},
    {10.0f, "M1.4 0L1.4 6.2A5 6.2 3.6 3.8 180 360L8.6 0"},
    {9.2f, "M0.9 0L4.6 10L8.3 0"},
    {12.8f, "M0.9 0L3.6 10L6.4 0L9.2 10L11.9 0"},
    {9.0f, "M1.1 0L7.9 10M7.9 0L1.1 10"},
    {9.0f, "M1 0L4.5 5.2L8 0M4.5 5.2L4.5 10"},
    {9.2f, "M1.4 0L7.8 0L1.4 10L7.9 10"},
    {4.6f, "M3.8 -0.5L1.6 -0.5L1.6 10.5L3.8 10.5"},
    {6.6f, "M1 -0.5L5.6 10.5"},
    {4.6f, "M0.8 -0.5L3 -0.5L3 10.5L0.8 10.5"},
    {8.6f, "M1.4 4L4.3 0.4L7.2 4"},
    {8.0f, "M0.6 11.6L7.4 11.6"},
    {3.8f, "M1.2 0L2.6 1.6"},
    {8.6f, "A4.3 6.5 3.1 3.5 0 360M7.4 3L7.4 10"},
    {8.6f, "M1.2 0L1.2 10A4.3 6.5 3.1 3.5 0 360"},
    {8.0f, "A4.3 6.5 3.1 3.5 45 315"},
    {8.6f, "M7.4 0L7.4 10A4.3 6.5 3.1 3.5 0 360"},
    {8.6f, "M1.2 6.5L7.4 6.5A4.3 6.5 3.1 3.5 0 320"},
    {5.4f, "M2.2 10L2.2 2.5A4.4 2.5 2.2 2.5 180 60M0.6 3L4.8 3"},
    {8.6f, "A4.3 6.5 3.1 3.5 0 360M7.4 3L7.4 10.5A4.3 10.5 3.1 2.5 0 -150"},
    {8.6f, "M1.2 0L1.2 10A4.3 6.3 3.1 3.3 180 0L7.4 10"},
    {2.5f, "M1.25 3L1.25 10M1.25 0.3L1.25 0.4"},
    {3.2f, "M2 3L2 11.5A0.5 11.5 1.5 1.5 0 -110M2 0.3L2 0.4"},
    {7.6f, "M1.2 0L1.2 10M6.6 3L1.2 7.6M3.3 5.8L6.8 10"},
    {2.5f, "M1.25 0L1.25 10"},
    {12.6f, "M1.2 3L1.2 10A3.75 6 2.55 3 180 0L6.3 10M6.3 6A8.85 6 2.55 3 180 0L11.4 10"},
    {8.6f, "M1.2 3L1.2 10A4.3 6.3 3.1 3.3 180 0L7.4 10"},
    {8.6f, "A4.3 6.5 3.1 3.5 0 360"},
    {8.6f, "M1.2 3L1.2 13A4.3 6.5 3.1 3.5 0 360"},
    {8.6f, "M7.4 3L7.4 13A4.3 6.5 3.1 3.5 0 360"},
    {5.8f, "M1.2 3L1.2 10A4.2 6.5 3 3.5 180 75"},
    {7.6f, "A3.9 4.75 2.5 1.75 25 270A3.9 8.25 2.6 1.75 90 -155"},
    {6.0f, "M2.4 0.8L2.4 8.5A4.4 8.5 2 1.5 180 290M0.8 3L5 3"},
    {8.6f, "M1.2 3L1.2 6.7A4.3 6.7 3.1 3.3 180 360M7.4 3L7.4 10"},
    {8.0f, "M1 3L4 10L7 3"},
    {11.2f, "M1 3L3.3 10L5.6 3L7.9 10L10.2 3"},
    {8.0f, "M1.2 3L6.8 10M6.8 3L1.2 10"},
    {8.2f, "M1 3L4.2 10.1M7.2 3L3.1 13"},
    {8.2f, "M1.3 3L6.8 3L1.3 10L6.9 10"},
    {5.6f, "M4.4 -0.5L3.4 -0.5L2.8 0.1L2.8 4.2L1.4 5L2.8 5.8L2.8 9.9L3.4 10.5L4.4 10.5"},
    {2.8f, "M1.4 -1L1.4 12"},
    {5.6f, "M1.2 -0.5L2.2 -0.5L2.8 0.1L2.8 4.2L4.2 5L2.8 5.8L2.8 9.9L2.2 10.5L1.2 10.5"},
    {8.0f, "A2.6 6.6 1.4 1.2 180 0A5.4 6.6 1.4 1.2 180 360"}
};

/** The shader of the pass: a rounded box or a round capped line per instance, its edge smoothed
 * over a pixel or blurred over more */
static const char *box_gpu_progress_code =
    "struct Out {\n"
    "    @builtin(position) position: vec4f,\n"
    "    @location(0) color: vec4f,\n"
    "    @location(1) @interpolate(flat) shape: vec4f,\n"
    "    @location(2) @interpolate(flat) param: vec4f,\n"
    "    @location(3) @interpolate(flat) kind: u32,\n"
    "};\n"
    "\n"
    "@vertex fn vs_main(\n"
    "    @builtin(vertex_index) vertex: u32,\n"
    "    @location(0) rect: vec4f,\n"
    "    @location(1) color: vec4f,\n"
    "    @location(2) shape: vec4f,\n"
    "    @location(3) param: vec4f,\n"
    "    @location(4) kind: u32) -> Out\n"
    "{\n"
    "    var corners = array<vec2f, 6>(vec2f(0.0, 0.0), vec2f(1.0, 0.0), vec2f(0.0, 1.0),\n"
    "        vec2f(0.0, 1.0), vec2f(1.0, 0.0), vec2f(1.0, 1.0));\n"
    "    var out: Out;\n"
    "    out.position = vec4f(mix(rect.xy, rect.zw, corners[vertex]), 0.0, 1.0);\n"
    "    out.color = color;\n"
    "    out.shape = shape;\n"
    "    out.param = param;\n"
    "    out.kind = kind;\n"
    "    return out;\n"
    "}\n"
    "\n"
    "@fragment fn fs_main(in: Out) -> @location(0) vec4f {\n"
    "    let p = in.position.xy;\n"
    "    var d = 0.0;\n"
    "    if (in.kind == 1u) {\n"
    "        let pa = p - in.shape.xy;\n"
    "        let ba = in.shape.zw - in.shape.xy;\n"
    "        let h = clamp(dot(pa, ba) / max(dot(ba, ba), 1e-6), 0.0, 1.0);\n"
    "        d = length(pa - ba * h) - in.param.x;\n"
    "    } else {\n"
    "        let c = cos(in.param.z);\n"
    "        let s = sin(in.param.z);\n"
    "        let q = p - in.shape.xy;\n"
    "        let r = vec2f(c * q.x + s * q.y, c * q.y - s * q.x);\n"
    "        let e = abs(r) - in.shape.zw + vec2f(in.param.x);\n"
    "        d = length(max(e, vec2f(0.0))) + min(max(e.x, e.y), 0.0) - in.param.x;\n"
    "        if (in.param.w > 0.0) {\n"
    "            d = abs(d + 0.5 * in.param.w) - 0.5 * in.param.w;\n"
    "        }\n"
    "    }\n"
    "    let soft = max(in.param.y, 1.0);\n"
    "    let cover = 1.0 - smoothstep(-0.5 * soft, 0.5 * soft, d);\n"
    "    return vec4f(in.color.rgb, in.color.a * cover);\n"
    "}\n";

/** What an instance of the pass draws */
typedef enum box_gpu_progress_kind_t {
    BOX_GPU_PROGRESS_KIND_BOX,      /**< A box with rounded corners, optionally turned */
    BOX_GPU_PROGRESS_KIND_LINE      /**< A line with round caps */
} box_gpu_progress_kind_t;

/** An instance of the pass, the layout of its vertex buffer */
typedef struct box_gpu_progress_quad_t {
    float rect[4];                  /**< Left, top, right and bottom it covers in clip space */
    float color[4];                 /**< Color the format of the image stores, and its alpha */
    float shape[4];                 /**< A box: its center and half its size in pixels; a line:
                                     *   its ends in pixels */
    float param[4];                 /**< Radius of the corners or of the line, pixels of the
                                     *   smoothed edge, turn of a box in radians and width of
                                     *   its outline, 0 to fill it */
    uint32_t kind;                  /**< box_gpu_progress_kind_t */
    uint32_t pad[3];                /**< Padding to 16 bytes */
} box_gpu_progress_quad_t;

/** A line of a glyph of the font */
typedef struct box_gpu_progress_stroke_t {
    float from[2];                  /**< Start in units of the font */
    float to[2];                    /**< End in units of the font */
} box_gpu_progress_stroke_t;

/** A pipeline of the pass for a color format */
typedef struct box_gpu_progress_pipeline_t {
    WGPUTextureFormat format;       /**< The format */
    WGPURenderPipeline pipeline;    /**< The pipeline, NULL when it could not be created */
} box_gpu_progress_pipeline_t;

/** Layout of the panel on an image */
typedef struct box_gpu_progress_layout_t {
    float width;                    /**< Width of the image in pixels */
    float height;                   /**< Height of the image in pixels */
    float scale;                    /**< Pixels of a point */
    double time;                    /**< Seconds of the world, which the animations follow */
    bool srgb;                      /**< The image encodes sRGB, its colors are linear */
} box_gpu_progress_layout_t;

/** A rounded box of the panel, in pixels */
typedef struct box_gpu_progress_box_t {
    float x;                        /**< Horizontal center */
    float y;                        /**< Vertical center */
    float w;                        /**< Half the width */
    float h;                        /**< Half the height */
    float radius;                   /**< Radius of the corners */
    float soft;                     /**< Width of the smoothed edge, 0 for a pixel */
    float angle;                    /**< Turn in radians */
    float outline;                  /**< Width of the outline, 0 to fill the box */
    uint32_t rgb;                   /**< Color as 0xRRGGBB in sRGB */
    float alpha;                    /**< Opacity */
} box_gpu_progress_box_t;

/** Size and color of a text of the panel */
typedef struct box_gpu_progress_font_t {
    float size;                     /**< Pixels of a unit of the font */
    float weight;                   /**< Pixels of the radius of the lines */
    uint32_t rgb;                   /**< Color as 0xRRGGBB in sRGB */
} box_gpu_progress_font_t;

/** State of the pass */
typedef struct box_gpu_progress_t {
    WGPUShaderModule module;        /**< The shader */
    WGPUPipelineLayout layout;      /**< Pipeline layout without bind groups */
    ecs_vec_t pipelines;            /**< box_gpu_progress_pipeline_t, one per format */
    ecs_vec_t quads;                /**< box_gpu_progress_quad_t of the draw */
    ecs_vec_t strokes;              /**< box_gpu_progress_stroke_t of the glyphs in their order */
    int32_t glyphs[BOX_GPU_PROGRESS_GLYPHS + 1]; /**< First stroke of each glyph, and the count */
    WGPUBuffer buffer;              /**< Vertex buffer of the instances */
    uint64_t buffer_size;           /**< Bytes of the buffer */
} box_gpu_progress_t;

/** Read a number of the path of a glyph.
 *
 * @param ptr The text, at the number or the spaces before it
 * @param out The number
 * @return The text after the number
 */
static const char* box_gpu_progress_number(
    const char *ptr,
    float *out)
{
    float sign = 1, value = 0, divisor = 1;
    bool fraction = false;
    while (*ptr == ' ') {
        ptr ++;
    }

    if (*ptr == '-') {
        sign = -1;
        ptr ++;
    }

    for (; (*ptr >= '0' && *ptr <= '9') || *ptr == '.'; ptr ++) {
        if (*ptr == '.') {
            fraction = true;
        } else {
            value = value * 10 + (float)(*ptr - '0');
            divisor *= fraction ? 10 : 1;
        }
    }

    *out = sign * value / divisor;

    return ptr;
}

/** Append the lines of an arc of a glyph.
 *
 * @param strokes The lines of the font
 * @param v Center, radii and the degrees from and to which it runs
 * @param pen The pen, moved to the end of the arc
 */
static void box_gpu_progress_arc(
    ecs_vec_t *strokes,
    const float v[6],
    float pen[2])
{
    float from = glm_rad(v[4]), to = glm_rad(v[5]);
    int32_t i, count = (int32_t)ceilf(fabsf(v[5] - v[4]) / BOX_GPU_PROGRESS_ARC_STEP);
    count = count < 1 ? 1 : count;
    pen[0] = v[0] + v[2] * cosf(from);
    pen[1] = v[1] - v[3] * sinf(from);
    for (i = 1; i <= count; i ++) {
        float a = from + (to - from) * (float)i / (float)count;
        box_gpu_progress_stroke_t *s = ecs_vec_append_t(NULL, strokes,
            box_gpu_progress_stroke_t);
        s->from[0] = pen[0];
        s->from[1] = pen[1];
        pen[0] = v[0] + v[2] * cosf(a);
        pen[1] = v[1] - v[3] * sinf(a);
        s->to[0] = pen[0];
        s->to[1] = pen[1];
    }
}

/** Append the lines of the path of a glyph.
 *
 * @param strokes The lines of the font
 * @param path The path
 */
static void box_gpu_progress_parse(
    ecs_vec_t *strokes,
    const char *path)
{
    float pen[2] = {0, 0};
    const char *ptr = path;
    while (*ptr) {
        char cmd = *ptr ++;
        float v[6] = {0};
        int32_t i, count = cmd == 'A' ? 6 : 2;
        for (i = 0; i < count; i ++) {
            ptr = box_gpu_progress_number(ptr, &v[i]);
        }

        if (cmd == 'A') {
            box_gpu_progress_arc(strokes, v, pen);
        } else {
            if (cmd == 'L') {
                *ecs_vec_append_t(NULL, strokes, box_gpu_progress_stroke_t) =
                    (box_gpu_progress_stroke_t){ { pen[0], pen[1] }, { v[0], v[1] } };
            }

            pen[0] = v[0];
            pen[1] = v[1];
        }
    }
}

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
    int32_t i;
    ecs_vec_init_t(NULL, &p->pipelines, box_gpu_progress_pipeline_t, 0);
    ecs_vec_init_t(NULL, &p->quads, box_gpu_progress_quad_t, 0);
    ecs_vec_init_t(NULL, &p->strokes, box_gpu_progress_stroke_t, 0);
    for (i = 0; i < BOX_GPU_PROGRESS_GLYPHS; i ++) {
        p->glyphs[i] = ecs_vec_count(&p->strokes);
        box_gpu_progress_parse(&p->strokes, box_gpu_progress_font[i].path);
    }

    p->glyphs[BOX_GPU_PROGRESS_GLYPHS] = ecs_vec_count(&p->strokes);
    p->module = wgpuDeviceCreateShaderModule(gpu->device, &desc);
    ecs_os_free(salted);
    p->layout = box_gpu_pipeline_layout_create(gpu, &layout);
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
    WGPUVertexAttribute attributes[5] = {
        { .format = WGPUVertexFormat_Float32x4, .offset = 0, .shaderLocation = 0 },
        { .format = WGPUVertexFormat_Float32x4, .offset = 16, .shaderLocation = 1 },
        { .format = WGPUVertexFormat_Float32x4, .offset = 32, .shaderLocation = 2 },
        { .format = WGPUVertexFormat_Float32x4, .offset = 48, .shaderLocation = 3 },
        { .format = WGPUVertexFormat_Uint32, .offset = 64, .shaderLocation = 4 }
    };
    WGPUVertexBufferLayout buffer = {
        .stepMode = WGPUVertexStepMode_Instance,
        .arrayStride = sizeof(box_gpu_progress_quad_t),
        .attributeCount = 5,
        .attributes = attributes
    };
    WGPUBlendState blend = {
        .color = {
            .operation = WGPUBlendOperation_Add,
            .srcFactor = WGPUBlendFactor_SrcAlpha,
            .dstFactor = WGPUBlendFactor_OneMinusSrcAlpha
        },
        .alpha = {
            .operation = WGPUBlendOperation_Add,
            .srcFactor = WGPUBlendFactor_One,
            .dstFactor = WGPUBlendFactor_OneMinusSrcAlpha
        }
    };
    WGPUColorTargetState target = {
        .format = format,
        .blend = &blend,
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

/** Append an instance of the panel that covers a rectangle of the image.
 *
 * @param p The pass
 * @param l The layout
 * @param bounds Left, top, right and bottom it covers in pixels
 * @param rgb Color as 0xRRGGBB in sRGB
 * @param alpha Opacity
 * @return The instance, to set its shape
 */
static box_gpu_progress_quad_t* box_gpu_progress_quad(
    box_gpu_progress_t *p,
    const box_gpu_progress_layout_t *l,
    const float bounds[4],
    uint32_t rgb,
    float alpha)
{
    box_gpu_progress_quad_t *q = ecs_vec_append_t(NULL, &p->quads, box_gpu_progress_quad_t);
    uint8_t c[3] = { (uint8_t)(rgb >> 16), (uint8_t)(rgb >> 8), (uint8_t)rgb };
    int32_t i;
    *q = (box_gpu_progress_quad_t){
        .rect = {
            bounds[0] / l->width * 2.0f - 1.0f,
            1.0f - bounds[1] / l->height * 2.0f,
            bounds[2] / l->width * 2.0f - 1.0f,
            1.0f - bounds[3] / l->height * 2.0f
        },
        .color = { 0, 0, 0, alpha }
    };
    for (i = 0; i < 3; i ++) {
        q->color[i] = l->srgb ? box_srgb8_to_linear(c[i]) : (float)c[i] / 255.0f;
    }

    return q;
}

/** Append a rounded box of the panel.
 *
 * @param p The pass
 * @param l The layout
 * @param b The box
 */
static void box_gpu_progress_box(
    box_gpu_progress_t *p,
    const box_gpu_progress_layout_t *l,
    const box_gpu_progress_box_t *b)
{
    float c = fabsf(cosf(b->angle)), s = fabsf(sinf(b->angle));
    float edge = (b->soft > 1 ? b->soft : 1) + 1;
    float w = b->w * c + b->h * s + edge, h = b->w * s + b->h * c + edge;
    float bounds[4] = { b->x - w, b->y - h, b->x + w, b->y + h };
    box_gpu_progress_quad_t *q = box_gpu_progress_quad(p, l, bounds, b->rgb, b->alpha);
    q->kind = BOX_GPU_PROGRESS_KIND_BOX;
    q->shape[0] = b->x;
    q->shape[1] = b->y;
    q->shape[2] = b->w;
    q->shape[3] = b->h;
    q->param[0] = b->radius < b->w && b->radius < b->h ? b->radius : (b->w < b->h ? b->w : b->h);
    q->param[1] = b->soft;
    q->param[2] = b->angle;
    q->param[3] = b->outline;
}

/** Append a round capped line of the panel.
 *
 * @param p The pass
 * @param l The layout
 * @param from Start in pixels
 * @param to End in pixels
 * @param font Radius and color of the line
 */
static void box_gpu_progress_line(
    box_gpu_progress_t *p,
    const box_gpu_progress_layout_t *l,
    const float from[2],
    const float to[2],
    const box_gpu_progress_font_t *font)
{
    float r = font->weight + 1;
    float bounds[4] = {
        (from[0] < to[0] ? from[0] : to[0]) - r, (from[1] < to[1] ? from[1] : to[1]) - r,
        (from[0] > to[0] ? from[0] : to[0]) + r, (from[1] > to[1] ? from[1] : to[1]) + r
    };
    box_gpu_progress_quad_t *q = box_gpu_progress_quad(p, l, bounds, font->rgb, 1);
    q->kind = BOX_GPU_PROGRESS_KIND_LINE;
    q->shape[0] = from[0];
    q->shape[1] = from[1];
    q->shape[2] = to[0];
    q->shape[3] = to[1];
    q->param[0] = font->weight;
}

/** Get the glyph of a character, '?' for characters outside printable ASCII.
 *
 * @param ch The character
 * @return Index of its glyph
 */
static int32_t box_gpu_progress_glyph(
    char ch)
{
    unsigned char c = (unsigned char)ch;

    return c >= 32 && c < 127 ? c - 32 : '?' - 32;
}

/** Measure a text of the panel.
 *
 * @param text The text
 * @param len Characters to measure
 * @param size Pixels of a unit of the font
 * @return Width in pixels
 */
static float box_gpu_progress_measure(
    const char *text,
    int32_t len,
    float size)
{
    float result = 0;
    int32_t i;
    for (i = 0; i < len; i ++) {
        result += (box_gpu_progress_font[box_gpu_progress_glyph(text[i])].advance +
            BOX_GPU_PROGRESS_TRACKING) * size;
    }

    return result;
}

/** Append the lines of a text of the panel.
 *
 * @param p The pass
 * @param l The layout
 * @param x Left of the first character in pixels
 * @param y Baseline in pixels
 * @param text The text
 * @param len Characters to draw
 * @param font Size and color of the text
 * @return Left of the character after the text in pixels
 */
static float box_gpu_progress_text(
    box_gpu_progress_t *p,
    const box_gpu_progress_layout_t *l,
    float x,
    float y,
    const char *text,
    int32_t len,
    const box_gpu_progress_font_t *font)
{
    const box_gpu_progress_stroke_t *strokes = ecs_vec_first(&p->strokes);
    float top = y - BOX_GPU_PROGRESS_CAP * font->size;
    int32_t i, s;
    for (i = 0; i < len; i ++) {
        int32_t glyph = box_gpu_progress_glyph(text[i]);
        for (s = p->glyphs[glyph]; s < p->glyphs[glyph + 1]; s ++) {
            float from[2] = {
                x + strokes[s].from[0] * font->size, top + strokes[s].from[1] * font->size };
            float to[2] = {
                x + strokes[s].to[0] * font->size, top + strokes[s].to[1] * font->size };
            box_gpu_progress_line(p, l, from, to, font);
        }

        x += (box_gpu_progress_font[glyph].advance + BOX_GPU_PROGRESS_TRACKING) * font->size;
    }

    return x;
}

/** Append a text of the panel cut to a width, ended with an ellipsis when it was cut.
 *
 * @param p The pass
 * @param l The layout
 * @param x Left of the first character in pixels
 * @param y Baseline in pixels
 * @param text The text
 * @param width Pixels the text may take
 * @param font Size and color of the text
 */
static void box_gpu_progress_text_fit(
    box_gpu_progress_t *p,
    const box_gpu_progress_layout_t *l,
    float x,
    float y,
    const char *text,
    float width,
    const box_gpu_progress_font_t *font)
{
    int32_t len = (int32_t)strnlen(text, BOX_RENDER_PROGRESS_NAME);
    int32_t dots = ecs_os_strlen(BOX_GPU_PROGRESS_ELLIPSIS);
    float ellipsis = box_gpu_progress_measure(BOX_GPU_PROGRESS_ELLIPSIS, dots, font->size);
    if (box_gpu_progress_measure(text, len, font->size) <= width) {
        box_gpu_progress_text(p, l, x, y, text, len, font);
        goto done;
    }

    while (len > 0 && box_gpu_progress_measure(text, len, font->size) + ellipsis > width) {
        len --;
    }

    while (len > 0 && text[len - 1] == ' ') {
        len --;
    }

    x = box_gpu_progress_text(p, l, x, y, text, len, font);
    box_gpu_progress_text(p, l, x, y, BOX_GPU_PROGRESS_ELLIPSIS, dots, font);
done:
    return;
}

/** Append the bar of a task: its track and the part that is done, or a sweep over the track
 * when the total of the task is not known.
 *
 * @param p The pass
 * @param l The layout
 * @param bar Left, top, width and height of the track in pixels
 * @param task The task
 */
static void box_gpu_progress_bar(
    box_gpu_progress_t *p,
    const box_gpu_progress_layout_t *l,
    const float bar[4],
    const box_render_progress_t *task)
{
    float r = bar[3] / 2, from = 0, to = 0;
    box_gpu_progress_box_t b = {
        .x = bar[0] + bar[2] / 2, .y = bar[1] + r, .w = bar[2] / 2, .h = r, .radius = r,
        .rgb = BOX_GPU_PROGRESS_TRACK, .alpha = 1
    };
    box_gpu_progress_box(p, l, &b);
    if (task->total > 0) {
        float frac = (float)task->done / (float)task->total;
        to = (frac < 0 ? 0 : frac > 1 ? 1 : frac) * bar[2];
        to = to > 0 && to < bar[3] ? bar[3] : to;
    } else {
        float phase = (float)(fmod(l->time, BOX_GPU_PROGRESS_SWEEP) / BOX_GPU_PROGRESS_SWEEP);
        float sweep = BOX_GPU_PROGRESS_SWEEP_WIDTH * bar[2];
        from = -sweep + phase * (bar[2] + sweep);
        to = from + sweep;
        from = from < 0 ? 0 : from;
        to = to > bar[2] ? bar[2] : to;
    }

    if (to - from >= 1) {
        b.x = bar[0] + (from + to) / 2;
        b.w = (to - from) / 2;
        b.rgb = BOX_GPU_PROGRESS_ACCENT;
        b.alpha = 1;
        box_gpu_progress_box(p, l, &b);
    }
}

/** Append the row of a task: its name, its units when its total is known and its bar.
 *
 * @param p The pass
 * @param l The layout
 * @param x Left of the row in pixels
 * @param y Top of the row in pixels
 * @param width Width of the row in pixels
 * @param task The task
 * @return Height of the row in pixels
 */
static float box_gpu_progress_task(
    box_gpu_progress_t *p,
    const box_gpu_progress_layout_t *l,
    float x,
    float y,
    float width,
    const box_render_progress_t *task)
{
    char units[32] = "";
    float s = l->scale, units_w = 0;
    box_gpu_progress_font_t font = {
        .size = BOX_GPU_PROGRESS_TEXT_SIZE * s,
        .weight = BOX_GPU_PROGRESS_TEXT_WEIGHT * BOX_GPU_PROGRESS_TEXT_SIZE * s,
        .rgb = BOX_GPU_PROGRESS_MUTED
    };
    float baseline = y + BOX_GPU_PROGRESS_CAP * font.size;
    float bar[4] = { x, baseline + BOX_GPU_PROGRESS_BAR_GAP * s, width,
        roundf(BOX_GPU_PROGRESS_BAR * s) };
    int32_t count = 0;
    if (task->total > 0) {
        count = snprintf(units, sizeof(units), "%d / %d", task->done, task->total);
        count = count > 0 && count < ECS_SIZEOF(units) ? count : 0;
        units_w = box_gpu_progress_measure(units, count, font.size);
        box_gpu_progress_text(p, l, x + width - units_w, baseline, units, count, &font);
        units_w += 12 * s;
    }

    font.rgb = task->blocking ? BOX_GPU_PROGRESS_TEXT : BOX_GPU_PROGRESS_MUTED;
    box_gpu_progress_text_fit(p, l, x, baseline, task->name, width - units_w, &font);
    box_gpu_progress_bar(p, l, bar, task);

    return bar[1] + bar[3] - y;
}

/** Append the box that bounces in the stage of the panel: it squashes on the ground, jumps and
 * turns a quarter in the air, over a glow that fades as it rises.
 *
 * @param p The pass
 * @param l The layout
 * @param x Horizontal center of the box in pixels
 * @param ground Height of the ground in pixels
 */
static void box_gpu_progress_bounce(
    box_gpu_progress_t *p,
    const box_gpu_progress_layout_t *l,
    float x,
    float ground)
{
    float s = l->scale, half = BOX_GPU_PROGRESS_BOX * s / 2;
    float u = (float)(fmod(l->time, BOX_GPU_PROGRESS_BOUNCE) / BOX_GPU_PROGRESS_BOUNCE);
    float rise = 0, angle = 0, squash = 0, c, sn;
    box_gpu_progress_box_t b = { .x = x, .radius = BOX_GPU_PROGRESS_BOX_RADIUS * s };
    if (u < BOX_GPU_PROGRESS_GROUND) {
        squash = sinf(GLM_PIf * u / BOX_GPU_PROGRESS_GROUND);
    } else {
        float f = (u - BOX_GPU_PROGRESS_GROUND) / (1 - BOX_GPU_PROGRESS_GROUND);
        rise = 4 * f * (1 - f);
        angle = GLM_PI_2f * f * f * (3 - 2 * f);
    }

    b.w = half * (1 + BOX_GPU_PROGRESS_SQUASH * squash);
    b.h = half * (1 - BOX_GPU_PROGRESS_SQUASH * squash);
    b.angle = angle;
    c = fabsf(cosf(angle));
    sn = fabsf(sinf(angle));
    b.y = ground - rise * BOX_GPU_PROGRESS_JUMP * s - (b.h * c + b.w * sn);

    box_gpu_progress_box_t glow = {
        .x = x, .y = ground + s, .w = half * (1.3f - 0.5f * rise) + 2 * squash * s,
        .h = 2.5f * s, .radius = 2.5f * s, .soft = 5 * s, .rgb = BOX_GPU_PROGRESS_ACCENT,
        .alpha = 0.45f * (1 - 0.7f * rise)
    };
    box_gpu_progress_box(p, l, &glow);
    b.rgb = BOX_GPU_PROGRESS_ACCENT;
    b.alpha = 1;
    box_gpu_progress_box(p, l, &b);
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
    float s = desc->point_width > 0 ? (float)desc->width / (float)desc->point_width : 1;
    box_gpu_progress_layout_t l = {
        .width = (float)desc->width,
        .height = (float)desc->height,
        .scale = s,
        .time = packet->time,
        .srgb = box_gpu_progress_srgb(format)
    };
    box_gpu_progress_font_t title = {
        .size = BOX_GPU_PROGRESS_TITLE_SIZE * s,
        .weight = BOX_GPU_PROGRESS_TITLE_WEIGHT * BOX_GPU_PROGRESS_TITLE_SIZE * s,
        .rgb = BOX_GPU_PROGRESS_TITLE_COLOR
    };
    float pad = BOX_GPU_PROGRESS_PAD * s, stage = BOX_GPU_PROGRESS_STAGE * s;
    float row = BOX_GPU_PROGRESS_CAP * BOX_GPU_PROGRESS_TEXT_SIZE * s +
        (BOX_GPU_PROGRESS_BAR_GAP + BOX_GPU_PROGRESS_ROW_GAP) * s +
        roundf(BOX_GPU_PROGRESS_BAR * s);
    float w = BOX_GPU_PROGRESS_WIDTH * s, h, x, y;
    w = w > l.width ? l.width : w;
    h = 2 * pad + BOX_GPU_PROGRESS_CAP * title.size + BOX_GPU_PROGRESS_TITLE_GAP * s +
        (float)count * row - (count ? BOX_GPU_PROGRESS_ROW_GAP * s : 0);
    h = h < BOX_GPU_PROGRESS_STAGE_HEIGHT * s ? BOX_GPU_PROGRESS_STAGE_HEIGHT * s : h;
    x = floorf((l.width - w) / 2);
    y = floorf((l.height - h) / 2);
    y = y < 0 ? 0 : y;
    ecs_vec_clear(&p->quads);

    box_gpu_progress_box_t panel = {
        .x = x + w / 2, .y = y + h / 2 + 10 * s, .w = w / 2 + 6 * s, .h = h / 2 + 6 * s,
        .radius = BOX_GPU_PROGRESS_RADIUS * s, .soft = 36 * s, .rgb = 0, .alpha = 0.45f
    };
    box_gpu_progress_box(p, &l, &panel);
    panel = (box_gpu_progress_box_t){
        .x = x + w / 2, .y = y + h / 2, .w = w / 2, .h = h / 2,
        .radius = BOX_GPU_PROGRESS_RADIUS * s, .rgb = BOX_GPU_PROGRESS_BACKGROUND, .alpha = 0.94f
    };
    box_gpu_progress_box(p, &l, &panel);
    panel.outline = roundf(s) < 1 ? 1 : roundf(s);
    panel.rgb = BOX_GPU_PROGRESS_BORDER;
    panel.alpha = 1;
    box_gpu_progress_box(p, &l, &panel);

    box_gpu_progress_bounce(p, &l, x + pad + BOX_GPU_PROGRESS_BOX * s,
        y + h / 2 + (BOX_GPU_PROGRESS_BOX + BOX_GPU_PROGRESS_JUMP) * s / 2);
    x += pad + stage;
    w -= 2 * pad + stage;
    y += pad + BOX_GPU_PROGRESS_CAP * title.size;
    box_gpu_progress_text(p, &l, x, y, BOX_GPU_PROGRESS_TITLE,
        ecs_os_strlen(BOX_GPU_PROGRESS_TITLE), &title);
    y += BOX_GPU_PROGRESS_TITLE_GAP * s;
    for (i = 0; i < count; i ++) {
        y += box_gpu_progress_task(p, &l, x, y, w, &tasks[i]) + BOX_GPU_PROGRESS_ROW_GAP * s;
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
    ecs_vec_fini_t(NULL, &p->strokes, box_gpu_progress_stroke_t);
    BOX_GPU_RELEASE(p->buffer, wgpuBufferRelease);
    BOX_GPU_RELEASE(p->layout, wgpuPipelineLayoutRelease);
    BOX_GPU_RELEASE(p->module, wgpuShaderModuleRelease);
    ecs_os_free(p);
    gpu->progress = NULL;
done:
    return;
}

#endif
