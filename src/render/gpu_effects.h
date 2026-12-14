/**
 * @file render/gpu_effects.h
 * @brief Limits, pass descriptions and per target state of the effect passes of gpu_effects.c.
 */

#ifndef BOX_RENDER_GPU_EFFECTS_H
#define BOX_RENDER_GPU_EFFECTS_H

#include "gpu.h"
#include "packet_effect.h"
#include "gpu_fog_volume.h"

#ifdef BOX_RENDER_WGPU

/** Color format of the edges SMAA finds */
#define BOX_GPU_SMAA_EDGES_FORMAT (WGPUTextureFormat_RG8Unorm)

/** Color format of the blending weights of SMAA */
#define BOX_GPU_SMAA_WEIGHTS_FORMAT (WGPUTextureFormat_RGBA8Unorm)

/** Format of the stencil that marks the pixels with SMAA edges */
#define BOX_GPU_SMAA_STENCIL_FORMAT (WGPUTextureFormat_Stencil8)

/** Format of the images of a chain in display range, after its tone map, which the passes read
 * sRGB encoded through a view of BOX_GPU_FX_LDR_VIEW_FORMAT */
#define BOX_GPU_FX_LDR_FORMAT (WGPUTextureFormat_RGBA8Unorm)

/** Format of the view the passes render and sample the images in display range through */
#define BOX_GPU_FX_LDR_VIEW_FORMAT (WGPUTextureFormat_RGBA8UnormSrgb)

/** Half resolution images of the depth of field passes */
#define BOX_GPU_DOF_IMAGES (4)

/** Bytes of the uniforms of an effect pass */
#define BOX_GPU_FX_UNIFORMS (512)

/** Steps of a resolve pass at most, one of each box_gpu_post_step_t */
#define BOX_GPU_POST_STEPS (8)

/** Bindings of the steps of a chain in the shaders that apply them, 16 to 24 (post.wgsl) */
#define BOX_GPU_FX_POST_BINDINGS (9)

/** Bloom mips at most */
#define BOX_GPU_BLOOM_MIPS (12)

/** Smallest edge of the last bloom mip, in pixels, of a chain that is long enough */
#define BOX_GPU_BLOOM_LEAF (4)

/** Prefilter levels of a bloom at most, the halvings of the image above the first mip */
#define BOX_GPU_BLOOM_PREFILTER (12)

/** Invocations along each axis of a workgroup of the bloom shader */
#define BOX_GPU_BLOOM_GROUP (8)

/** Bytes between the blends of the upsample steps, the uniform offset alignment */
#define BOX_GPU_BLOOM_STEP (256)

/** Entry points of the bloom shader */
#define BOX_GPU_BLOOM_ENTRIES (5)

/** Bins of the luminance histogram of the exposure */
#define BOX_GPU_EXPOSURE_BINS (256)

/** Pixels along each axis of a workgroup of the histogram pass */
#define BOX_GPU_EXPOSURE_GROUP (16)

#define BOX_GPU_EXPOSURE_SAMPLES (1u << 21)

/** Stops the exposure is clamped to when no bound is set */
#define BOX_GPU_EXPOSURE_LIMIT (60.0f)

/** Format of the Tony McMapface LUT, a core sampleable and filterable format of WebGPU */
#define BOX_GPU_TONY_FORMAT (WGPUTextureFormat_RGB9E5Ufloat)

/** Kind of state that holds the measured exposure, next to box_render_effect_kind_t */
#define BOX_GPU_FX_MEASURE (100)

/** Kind of state of the uniforms of a resolve pass, keyed by its place among the resolve passes
 * of the chain */
#define BOX_GPU_FX_RESOLVE (101)

/** Packets the effect states and Gtao images of a view and the HDR images of a target are kept
 * unused before the purge of the view states releases them */
#define BOX_GPU_FX_IDLE (8)

/** How a pass writes its output */
typedef enum box_gpu_fx_blend_t {
    BOX_GPU_FX_REPLACE,     /**< Replace the output */
    BOX_GPU_FX_OVER         /**< Premultiplied alpha over the output */
} box_gpu_fx_blend_t;

/** How a pass uses the stencil of the SMAA edges */
typedef enum box_gpu_fx_stencil_t {
    BOX_GPU_FX_NO_STENCIL,  /**< No stencil */
    BOX_GPU_FX_MARK,        /**< Clears the stencil and marks the pixels it writes */
    BOX_GPU_FX_MASKED       /**< Shades the marked pixels alone */
} box_gpu_fx_stencil_t;

/** A pointwise step of the effect chain, a code of the steps of etc/shaders/include/post.wgsl */
typedef enum box_gpu_post_step_t {
    BOX_GPU_POST_NONE,              /**< Past the last step */
    BOX_GPU_POST_FOG,               /**< Height fog */
    BOX_GPU_POST_BLOOM,             /**< The composite of a bloom */
    BOX_GPU_POST_EXPOSURE,          /**< Scale by an adapted exposure */
    BOX_GPU_POST_PBR_NEUTRAL,       /**< Tone map with PBR Neutral */
    BOX_GPU_POST_TONY,              /**< Tone map with Tony McMapface */
    BOX_GPU_POST_GRADING,           /**< Color grading */
    BOX_GPU_POST_VIGNETTE           /**< Vignette */
} box_gpu_post_step_t;

/** Shaders of the fullscreen effect passes besides the resolve pass, each with a bind group
 * layout of its own */
#define BOX_GPU_FX_LAYOUTS (5)

/** Bindings past the input, sampler and uniforms of an effect shader that a pass fills from
 * its chain: the depth of the view at binding 3 */
#define BOX_GPU_FX_DEPTH (1u << 0)

/** The second image of a pass at binding 4, box_gpu_fx_pass_t.aux */
#define BOX_GPU_FX_AUX (1u << 1)

/** The uniforms of the view at binding 7 */
#define BOX_GPU_FX_VIEW (1u << 2)

/** The bindings of the passes of an effect shader */
typedef struct box_gpu_fx_layout_t {
    uint32_t shader;                /**< Shader handle */
    uint32_t bindings;              /**< BOX_GPU_FX_DEPTH, BOX_GPU_FX_AUX and BOX_GPU_FX_VIEW */
    WGPUBindGroupLayout layout;     /**< The input image, sampler and uniforms at 0 to 2, those
                                     *   bindings, then the ones a pass passes itself */
    WGPUPipelineLayout pipeline_layout; /**< Pipeline layout of the passes */
} box_gpu_fx_layout_t;

/** A render pipeline of an effect shader entry point, format, blend, stencil and steps */
typedef struct box_gpu_fx_pipeline_t {
    uint32_t shader;                /**< Shader handle */
    const char *entry;              /**< Fragment entry point */
    WGPUTextureFormat format;       /**< Format of the output */
    box_gpu_fx_blend_t blend;       /**< How the output is written */
    box_gpu_fx_stencil_t stencil;   /**< How it uses the stencil */
    uint32_t steps;                 /**< Steps of a resolve pass, its override constant */
    box_gpu_render_stage_t stage;   /**< The pipeline */
} box_gpu_fx_pipeline_t;

/** State of an effect of a view in a target, part of the state of the view, kept until the
 * effect went unused for BOX_GPU_FX_IDLE packets */
typedef struct box_gpu_fx_state_t {
    ecs_entity_t effect;            /**< Effect entity */
    int32_t kind;                   /**< box_render_effect_kind_t or a BOX_GPU_FX_ kind */
    int64_t frame;                  /**< Frame of the last packet that used the state */
    WGPUBuffer uniforms;            /**< Uniforms of the passes */
    WGPUBuffer histogram;           /**< Luminance histogram of a measured exposure */
    WGPUBuffer exposure;            /**< Adapted exposure */
    WGPUTexture bloom;              /**< Mip chain of a bloom */
    WGPUTextureView mips[BOX_GPU_BLOOM_MIPS]; /**< View of every mip */
    int32_t mip_count;              /**< Mips of the chain */
    uint32_t width;                 /**< Width of the first mip */
    uint32_t height;                /**< Height of the first mip */
    uint32_t render_width;          /**< Render width the chain was made for */
    uint32_t render_height;         /**< Render height the chain was made for */
    WGPUTexture prefilter;          /**< Halvings of the image above the first mip of a bloom,
                                     *   NULL when the first mip is half the image */
    WGPUTextureView prefilter_mips[BOX_GPU_BLOOM_PREFILTER]; /**< View of every level */
    int32_t prefilter_count;        /**< Levels of the prefilter */
    WGPUTexture up;                 /**< Upsampled levels of a bloom, one fewer than the chain */
    WGPUTextureView up_mips[BOX_GPU_BLOOM_MIPS]; /**< View of every upsampled level */
    WGPUBuffer steps;               /**< Blend of each upsample, BOX_GPU_BLOOM_STEP bytes apart */
    ecs_vec_t groups;               /**< box_gpu_cached_group_t, the bind groups of the
                                     *   dispatches of a bloom */
} box_gpu_fx_state_t;

/** Images of a chain, in box_gpu_fx_target_t.images: two HDR images, the first of which the
 * forward pass renders into, and two in display range, created on first use */
typedef enum box_gpu_fx_image_t {
    BOX_GPU_FX_HDR,                 /**< The image the forward pass renders into */
    BOX_GPU_FX_HDR_NEXT,            /**< The other HDR image */
    BOX_GPU_FX_LDR,                 /**< An image in display range */
    BOX_GPU_FX_LDR_NEXT,            /**< The other image in display range */
    BOX_GPU_FX_IMAGES               /**< Number of images */
} box_gpu_fx_image_t;

/** Images of the chains of the views of a target, the size it renders at, kept until no view of
 * the target ran effects for BOX_GPU_FX_IDLE packets */
typedef struct box_gpu_fx_target_t {
    int64_t frame;                  /**< Frame of the last packet that used the images */
    int32_t width;                  /**< Render width */
    int32_t height;                 /**< Render height */
    WGPUTexture images[BOX_GPU_FX_IMAGES]; /**< The images the passes of a chain alternate
                                     *   between, box_gpu_fx_image_t */
    WGPUTextureView views[BOX_GPU_FX_IMAGES]; /**< Views of the images, sRGB for those in
                                     *   display range */
    WGPUTextureView encoded[BOX_GPU_FX_IMAGES]; /**< Views of the images in display range that
                                     *   read their sRGB encoded values, NULL for the others */
    WGPUTexture smaa_edges;         /**< Edges of SMAA, created on first use */
    WGPUTextureView smaa_edges_view; /**< View of the edges */
    WGPUTexture smaa_weights;       /**< Blending weights of SMAA, created on first use */
    WGPUTextureView smaa_weights_view; /**< View of the blending weights */
    WGPUTexture smaa_stencil;       /**< Stencil of the pixels with edges, created with them */
    WGPUTextureView smaa_stencil_view; /**< View of the stencil */
    WGPUTexture dof[BOX_GPU_DOF_IMAGES]; /**< Half resolution images of the depth of field,
                                     *   created on first use */
    WGPUTextureView dof_views[BOX_GPU_DOF_IMAGES]; /**< Views of the depth of field images */
    ecs_vec_t groups;               /**< box_gpu_cached_group_t, the bind groups of the passes
                                     *   of the chains of its views */
} box_gpu_fx_target_t;

/** The compute pipelines of the entry points that apply the steps of a chain before them, for
 * one set of steps: the steps are pipeline constants (step0 to step7 of post.wgsl) */
typedef struct box_gpu_fx_specialized_t {
    uint32_t steps;                 /**< The steps, 4 bits each, the first in the lowest bits */
    box_gpu_compute_set_t measure;  /**< The luminance histogram of an exposure */
} box_gpu_fx_specialized_t;

struct box_gpu_effects_t {
    box_gpu_fx_layout_t layouts[BOX_GPU_FX_LAYOUTS]; /**< Bindings of the passes of each
                                     *   effect shader */
    WGPUBindGroupLayout resolve_layout; /**< Bindings of the resolve pass: the image and the
                                     *   bindings of its steps */
    WGPUPipelineLayout resolve_pipeline_layout; /**< Pipeline layout of the resolve pass */
    WGPUBindGroupLayout measure_layout; /**< Bindings of the exposure compute passes and of
                                     *   the steps of the chain before them */
    WGPUPipelineLayout measure_pipeline_layout; /**< Pipeline layout of the compute passes */
    box_gpu_compute_set_t measure;  /**< Pipeline that adapts the exposure */
    WGPUBindGroupLayout bloom_layout; /**< Bindings of the bloom compute passes */
    WGPUPipelineLayout bloom_pipeline_layout; /**< Pipeline layout of the bloom passes */
    box_gpu_compute_set_t bloom;    /**< Pipeline of each bloom entry point */
    ecs_vec_t specialized;          /**< box_gpu_fx_specialized_t, by the steps they apply */
    WGPUTextureView placeholder_view; /**< Image bound where a pass reads no second image */
    WGPUTextureView placeholder_depth_view; /**< Depth bound by the steps of a target without
                                     *   one */
    WGPUTextureView placeholder_3d_view; /**< Volume a tone map without the Tony McMapface
                                     *   LUT binds */
    WGPUTexture smaa_area;          /**< Area texture of SMAA, uploaded on first use */
    WGPUTextureView smaa_area_view; /**< View of the area texture */
    WGPUTexture smaa_search;        /**< Search texture of SMAA, uploaded with the area */
    WGPUTextureView smaa_search_view; /**< View of the search texture */
    WGPUTexture tony;               /**< The Tony McMapface LUT, loaded on first use */
    WGPUTextureView tony_view;      /**< View of the LUT */
    bool tony_failed;               /**< The LUT could not be loaded, which was logged once */
    WGPUBuffer unit_exposure;       /**< Exposure of 0 stops, which steps without a measured
                                     *   exposure bind */
    ecs_vec_t pipelines;            /**< box_gpu_fx_pipeline_t */
    box_gpu_fx_target_t *current;   /**< Images of the view being rendered */
};

/** Uniforms of a color grading step, matching Grading in etc/shaders/include/grading.wgsl */
typedef struct box_gpu_grading_uniforms_t {
    float balance[3][4];            /**< Rows of the white balance matrix times the exposure */
    float params[4];                /**< Contrast, saturation, vibrance, 1 for display range */
    float lift[4];                  /**< Lift, LUT strength */
    float gain[4];                  /**< Gain, slices of the LUT or 0 for none */
    float inv_gamma[4];             /**< 1 / gamma, 1 when lift or gamma change the color */
} box_gpu_grading_uniforms_t;

/** Uniforms of a vignette step, matching Vignette in etc/shaders/include/vignette.wgsl */
typedef struct box_gpu_vignette_uniforms_t {
    float params[4];                /**< Intensity, radius, smoothness, roundness */
    float shape[4];                 /**< Center x and y, width over height of the image, unused */
    float color[4];                 /**< Linear color of the vignette, unused */
} box_gpu_vignette_uniforms_t;

/** Uniforms of the steps of a resolve pass, matching Post in etc/shaders/include/post.wgsl */
typedef struct box_gpu_post_uniforms_t {
    box_gpu_height_fog_t fog;       /**< The fog of a BOX_GPU_POST_FOG step */
    float bloom[4];                 /**< Blend of the first mip of a BOX_GPU_POST_BLOOM step */
    box_gpu_grading_uniforms_t grading; /**< The grading of a BOX_GPU_POST_GRADING step */
    box_gpu_vignette_uniforms_t vignette; /**< The vignette of a BOX_GPU_POST_VIGNETTE step */
} box_gpu_post_uniforms_t;

/** The pointwise steps of a chain since its last resolve pass, which the next one applies to
 * the image: at most one step of each kind, so a step of a kind it holds resolves it first */
typedef struct box_gpu_fx_program_t {
    box_gpu_post_uniforms_t u;      /**< Uniforms of the steps */
    uint32_t steps;                 /**< The steps, 4 bits each, the first in the lowest bits */
    int32_t count;                  /**< Steps */
    uint32_t kinds;                 /**< Bit 1 << box_gpu_post_step_t of each step, both tone
                                     *   maps at the bit of BOX_GPU_POST_PBR_NEUTRAL */
    WGPUTextureView glow;           /**< First mip of the bloom step, NULL without one */
    WGPUTextureView sky;            /**< Sky color of the fog step, NULL for none */
    WGPUTextureView lut;            /**< LUT of the grading step, NULL for none */
    WGPUTextureView tony;           /**< The Tony McMapface LUT of its tone map, NULL for none */
    WGPUBuffer exposure;            /**< Adapted exposure of the exposure step, NULL for none */
} box_gpu_fx_program_t;

/** One fullscreen effect pass: its pipeline, inputs and output */
typedef struct box_gpu_fx_pass_t {
    uint32_t shader;                /**< Shader handle */
    const char *vertex;             /**< Vertex entry point, NULL for vs */
    const char *entry;              /**< Fragment entry point */
    WGPUTextureView input;          /**< Image at binding 0 */
    WGPUTextureView aux;            /**< Image at binding 4 of a shader with BOX_GPU_FX_AUX,
                                     *   NULL for the placeholder */
    WGPUBuffer uniforms;            /**< Uniforms at binding 2 */
    const WGPUBindGroupEntry *entries; /**< The other bindings of the shader, NULL for none */
    uint32_t entry_count;           /**< The other bindings of the shader */
    WGPUTextureView output;         /**< Image the pass writes */
    WGPUTextureFormat format;       /**< Format of the output */
    box_gpu_fx_blend_t blend;       /**< How the output is written */
    box_gpu_fx_stencil_t stencil;   /**< How it uses the stencil of the SMAA edges */
} box_gpu_fx_pass_t;

/** Where the effect of a chain writes and what it reads */
typedef struct box_gpu_fx_ctx_t {
    box_gpu_target_t *t;            /**< The target */
    box_gpu_fx_target_t *ft;        /**< Images of the target */
    box_gpu_view_state_t *state;    /**< State of the view in the target */
    WGPUCommandEncoder encoder;     /**< The encoder of the frame */
    const box_render_packet_t *packet; /**< The packet */
    const box_render_view_t *v;     /**< The view */
    uint64_t view_offset;           /**< Offset of the uniforms of the view in the view buffer */
    box_gpu_fx_program_t *program;  /**< Steps since the last resolve pass */
    int32_t resolves;               /**< Resolve passes recorded, which keys the state of the
                                     *   next one */
    WGPUTextureView input;          /**< Image so far */
    WGPUTextureView input_encoded;  /**< The image read sRGB encoded when it is in display
                                     *   range, else NULL */
    WGPUTextureView output;         /**< Image the effect writes */
    WGPUTextureFormat format;       /**< Format of the output */
    box_gpu_fx_blend_t blend;       /**< How the effect writes its output */
} box_gpu_fx_ctx_t;

/** Uniforms of the exposure passes, matching Settings in etc/shaders/exposure.wgsl */
typedef struct box_gpu_measure_uniforms_t {
    float range[4];                 /**< Min log luminance, its range, low and high percentile */
    float adapt[4];                 /**< Speed up, speed down, log2 min and max brightness */
    float target[4];                /**< Log2 target, compensation, log2 min and max exposure */
    float frame[4];                 /**< Frame delta, 1 with a target brightness, stride between
                                     *   the pixels it measures, unused */
} box_gpu_measure_uniforms_t;

/** Uniforms of the bloom passes, matching Bloom in etc/shaders/bloom.wgsl */
typedef struct box_gpu_bloom_uniforms_t {
    float threshold[4];             /**< Threshold, threshold - knee, 2 knee, 0.25 / knee */
    float params[4];                /**< Firefly clamp, blend of the first mip, history blend */
    float first[4];                 /**< Size of a texel of the first mip in uv */
} box_gpu_bloom_uniforms_t;

/** Uniforms of the SMAA passes, matching Smaa in etc/shaders/smaa.wgsl */
typedef struct box_gpu_smaa_uniforms_t {
    float metrics[4];               /**< 1 / width, 1 / height, width, height */
    float params[4];                /**< Threshold, search steps, diagonal search steps,
                                     *   corner rounding 0..1 */
    float encoded[4];               /**< 1 when the image is read sRGB encoded, three unused */
} box_gpu_smaa_uniforms_t;

/** Uniforms of the FXAA pass, matching Fxaa in etc/shaders/fxaa.wgsl */
typedef struct box_gpu_fxaa_uniforms_t {
    float params[4];                /**< Edge threshold, least threshold, subpixel blend, unused */
    float texel[4];                 /**< 1 / width, 1 / height of the image, two unused */
} box_gpu_fxaa_uniforms_t;

/** Uniforms of the chromatic aberration pass, matching ChromaticAberration in
 * etc/shaders/chromatic_aberration.wgsl */
typedef struct box_gpu_chromatic_aberration_uniforms_t {
    float params[4];                /**< Largest offset in pixels, taps, falloff, 1 / distance
                                     *   from the center to its farthest corner in pixels */
    float shape[4];                 /**< Center x and y in pixels, 1 / width, 1 / height */
} box_gpu_chromatic_aberration_uniforms_t;

/** Uniforms of the depth of field passes, matching Dof in etc/shaders/depth_of_field.wgsl */
typedef struct box_gpu_dof_uniforms_t {
    float depth[4];                 /**< View depth of a reversed Z depth d:
                                     *   (x + y * d) / (z * d + w) */
    float focus[4];                 /**< Focus distance, focus range, near and far transition */
    float params[4];                /**< Largest radius in half resolution pixels, 1 when the
                                     *   near field blurs, CoC of a pixel without geometry,
                                     *   unused */
    float tilt[4];                  /**< Band center, band half height, transition, in units
                                     *   of the image height, 1 for a tilt shift */
    float tilt_normal[4];           /**< Sin and cos of the band angle, width over height,
                                     *   unused */
} box_gpu_dof_uniforms_t;

/** Create a 2D image that passes render into and sample.
 *
 * @param gpu The backend
 * @param width Width in pixels
 * @param height Height in pixels
 * @param format Color format
 * @param mips Mip levels
 * @return The texture
 */
WGPUTexture box_gpu_fx_texture(
    box_gpu_t *gpu,
    uint32_t width,
    uint32_t height,
    WGPUTextureFormat format,
    uint32_t mips);

/** Record a fullscreen effect pass.
 *
 * @param gpu The backend
 * @param ctx The chain
 * @param pass The pass
 * @return Whether the pass was recorded, false while its shader has no module
 */
bool box_gpu_fx_draw(
    box_gpu_t *gpu,
    const box_gpu_fx_ctx_t *ctx,
    const box_gpu_fx_pass_t *pass);

/** Get the state of an effect of a view in a target, created on first use.
 *
 * @param gpu The backend
 * @param ctx The chain
 * @param effect The effect entity
 * @param kind Kind of state
 * @return The state, marked as used by the packet
 */
box_gpu_fx_state_t* box_gpu_fx_state(
    box_gpu_t *gpu,
    const box_gpu_fx_ctx_t *ctx,
    ecs_entity_t effect,
    int32_t kind);

/** Write the uniforms of a state.
 *
 * @param gpu The backend
 * @param s The state
 * @param data The uniforms
 * @param size Bytes of the uniforms, at most BOX_GPU_FX_UNIFORMS
 */
void box_gpu_fx_uniforms(
    box_gpu_t *gpu,
    box_gpu_fx_state_t *s,
    const void *data,
    size_t size);

/** Release the half resolution images of the depth of field of a target.
 *
 * @param ft The images
 */
void box_gpu_fx_dof_release(
    box_gpu_fx_target_t *ft);

/** Append a step to the steps of a chain.
 *
 * @param p The steps, without a step of its kind
 * @param step The step
 */
void box_gpu_fx_step_add(
    box_gpu_fx_program_t *p,
    box_gpu_post_step_t step);

/** Add the step of a height fog to the steps of a chain, lit by the sun and ambient light of the
 * scene of the view, or colored by the sky of a view that renders the atmosphere the fog refers
 * to.
 *
 * @param gpu The backend
 * @param ctx The chain, whose steps have no fog
 * @param e The pass
 */
void box_gpu_fx_fog(
    box_gpu_t *gpu,
    const box_gpu_fx_ctx_t *ctx,
    const box_render_effect_t *e);

/** Record the passes of SMAA 1x: the color edges of the image into the edge image and the
 * stencil, the blending weights of the pixels with edges into the weight image, then the image
 * blended with its neighbors by the weights into the output.
 *
 * @param gpu The backend
 * @param ctx The chain
 * @param e The pass
 * @return Whether the image was written to the output
 */
bool box_gpu_fx_smaa(
    box_gpu_t *gpu,
    const box_gpu_fx_ctx_t *ctx,
    const box_render_effect_t *e);

/** Record an FXAA pass.
 *
 * @param gpu The backend
 * @param ctx The chain
 * @param e The pass
 * @return Whether the pass was recorded
 */
bool box_gpu_fx_fxaa(
    box_gpu_t *gpu,
    const box_gpu_fx_ctx_t *ctx,
    const box_render_effect_t *e);

/** Record a chromatic aberration pass.
 *
 * @param gpu The backend
 * @param ctx The chain
 * @param e The pass
 * @return Whether the pass was recorded
 */
bool box_gpu_fx_chromatic_aberration(
    box_gpu_t *gpu,
    const box_gpu_fx_ctx_t *ctx,
    const box_render_effect_t *e);

/** Record the depth of field passes: the half resolution image with its circle of confusion,
 * the dilated near CoC, the far and near gathers, their median filter and the composite at full
 * resolution. A largest radius of 0 records nothing.
 *
 * @param gpu The backend
 * @param ctx The chain
 * @param e The pass
 * @return Whether the image was written to the output
 */
bool box_gpu_fx_depth_of_field(
    box_gpu_t *gpu,
    const box_gpu_fx_ctx_t *ctx,
    const box_render_effect_t *e);

/** Create the layouts and placeholders of the effect passes.
 *
 * @param gpu The backend
 */
void box_gpu_effects_init(
    box_gpu_t *gpu);

/** Release the pipelines, layouts, HDR targets and the state of the effect passes.
 *
 * @param gpu The backend
 */
void box_gpu_effects_fini(
    box_gpu_t *gpu);

/** Get the HDR target a view with effects renders its forward pass into.
 *
 * @param gpu The backend
 * @param t The target
 * @param packet The packet
 * @param v The view
 * @return The HDR image, NULL for a view without effects, which renders into the target
 */
WGPUTextureView box_gpu_effects_begin(
    box_gpu_t *gpu,
    box_gpu_target_t *t,
    const box_render_packet_t *packet,
    const box_render_view_t *v);

/** Get the texture of the HDR image box_gpu_effects_begin returned for the view being drawn.
 *
 * @param gpu The backend
 * @return The texture, NULL when the view has no effects
 */
WGPUTexture box_gpu_effects_image(
    box_gpu_t *gpu);

/** Get the height fog the apply draw of the fog volumes of a view applies in place of its fog
 * pass: its first effect when that is a HeightFog and the view clears its image, whose alpha
 * the apply draw keeps.
 *
 * @param gpu The backend
 * @param t The target
 * @param packet The packet
 * @param v The view
 * @param u Receives the uniforms of the fog
 * @param sky Receives the color of the sky the fog takes, a placeholder when it has none
 * @return Whether the view has a height fog to apply
 */
bool box_gpu_effects_height_fog(
    box_gpu_t *gpu,
    const box_gpu_target_t *t,
    const box_render_packet_t *packet,
    const box_render_view_t *v,
    box_gpu_height_fog_t *u,
    WGPUTextureView *sky);

/** Record the effect passes of a view over its HDR image, the last one writing the target.
 *
 * @param gpu The backend
 * @param t The target
 * @param encoder The encoder of the frame
 * @param packet The packet
 * @param v The view, whose forward pass rendered into the image box_gpu_effects_begin returned
 * @param slot Slot of the uniforms of the view in the view buffer
 * @param color The texture view of the target the views render into
 */
void box_gpu_effects_run(
    box_gpu_t *gpu,
    box_gpu_target_t *t,
    WGPUCommandEncoder encoder,
    const box_render_packet_t *packet,
    const box_render_view_t *v,
    int32_t slot,
    WGPUTextureView color);

/** Release the effect states of a view that went unused for BOX_GPU_FX_IDLE packets.
 *
 * @param gpu The backend
 * @param s The state of the view
 * @param all Release every effect state whether or not it was used
 */
void box_gpu_fx_states_purge(
    box_gpu_t *gpu,
    box_gpu_view_state_t *s,
    bool all);

/** Release the HDR images of a target when no view of it ran effects for BOX_GPU_FX_IDLE
 * packets.
 *
 * @param gpu The backend
 * @param t The target
 * @param all Release them whether or not they were used
 */
void box_gpu_fx_target_purge(
    box_gpu_t *gpu,
    box_gpu_target_t *t,
    bool all);

/** Create the layouts of the Gtao passes and the white image of views without Gtao.
 *
 * @param gpu The backend
 */
void box_gpu_gtao_init(
    box_gpu_t *gpu);

/** Release the pipelines, layouts and images of Gtao.
 *
 * @param gpu The backend
 */
void box_gpu_gtao_fini(
    box_gpu_t *gpu);

/** Get the 1x1 image of an AO of 1 bound as the ambient occlusion of a view without Gtao.
 *
 * @param gpu The backend
 * @return The view of the image
 */
WGPUTextureView box_gpu_gtao_white(
    box_gpu_t *gpu);

/** Get the ambient occlusion image a view binds for its forward pass, created or resized to the
 * working resolution, when the view applies Gtao (box_render_view_gtao_t) and its shader is
 * ready. It holds the AO term and the view depth of each working pixel, which the forward pass
 * upsamples at half resolution.
 *
 * Call it only for a view that draws its depth prepass; box_gpu_gtao_record then fills the image
 * between the last prepass and the forward pass.
 *
 * @param gpu The backend
 * @param t The target
 * @param packet The packet
 * @param v The view
 * @return The view of the image, NULL when the view does not apply Gtao this frame
 */
WGPUTextureView box_gpu_gtao_begin(
    box_gpu_t *gpu,
    box_gpu_target_t *t,
    const box_render_packet_t *packet,
    const box_render_view_t *v);

/** Record the Gtao passes of a view from the depth of its prepass: the prefilter into the depth
 * mips, the main pass and the denoise passes, the last of which writes the image
 * box_gpu_gtao_begin returned.
 *
 * @param gpu The backend
 * @param t The target
 * @param encoder The encoder of the frame
 * @param v The view, for which box_gpu_gtao_begin returned an image this frame
 */
void box_gpu_gtao_record(
    box_gpu_t *gpu,
    box_gpu_target_t *t,
    WGPUCommandEncoder encoder,
    const box_render_view_t *v);

/** Release the Gtao images of a view when it did not apply Gtao for BOX_GPU_FX_IDLE packets.
 *
 * @param gpu The backend
 * @param s The state of the view
 * @param all Release them whether or not they were used
 */
void box_gpu_gtao_purge(
    box_gpu_t *gpu,
    box_gpu_view_state_t *s,
    bool all);

#endif

#endif
