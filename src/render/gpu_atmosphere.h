/**
 * @file render/gpu_atmosphere.h
 * @brief Atmosphere LUTs, sky, planet atmospheres and the star field of the webgpu backend.
 */

#ifndef BOX_RENDER_GPU_ATMOSPHERE_H
#define BOX_RENDER_GPU_ATMOSPHERE_H

#include "gpu.h"
#include "packet_atmosphere.h"

#ifdef BOX_RENDER_WGPU

/** Create the layouts, sampler and timestamp queries of the atmosphere passes.
 *
 * @param gpu The backend
 */
void box_gpu_atmosphere_init(
    box_gpu_t *gpu);

/** Release the LUTs, view states, pipelines, layouts and queries of the atmosphere passes.
 *
 * @param gpu The backend
 */
void box_gpu_atmosphere_fini(
    box_gpu_t *gpu);

/** Create, update or release the LUTs of an atmosphere from a BOX_RENDER_ATMOSPHERE resource;
 * a create or an update builds them before the next targets.
 *
 * @param gpu The backend
 * @param op What happens to the LUTs
 * @param handle Handle of the LUTs
 * @param desc The medium, NULL for a release
 */
void box_gpu_atmosphere_apply(
    box_gpu_t *gpu,
    box_render_resource_op_t op,
    uint32_t handle,
    const box_render_atmosphere_desc_t *desc);

/** Advance the timestamps of the atmosphere passes and build the LUTs that wait for a build,
 * after the resources of a packet applied and before its targets.
 *
 * LUTs wait while the atmosphere shader has no module, and build again after it recompiled.
 *
 * @param gpu The backend
 * @param packet The packet
 */
void box_gpu_atmosphere_build(
    box_gpu_t *gpu,
    const box_render_packet_t *packet);

/** Take the request of a BOX_RENDER_ATMOSPHERE_ENVIRONMENT resource to render the sky of an
 * atmosphere into the cubemap of an environment, replacing one of the handle that still waits.
 *
 * @param gpu The backend
 * @param handle Handle of the cubemap
 * @param desc The request, NULL to drop the one of the handle
 */
void box_gpu_atmosphere_environment_apply(
    box_gpu_t *gpu,
    uint32_t handle,
    const box_render_atmosphere_env_t *desc);

/** Render the environments of atmospheres that wait for it, after box_gpu_atmosphere_build
 * and before box_gpu_environment_process: the sky view LUT of the scene at its ground
 * altitude, then mip 0 of the cubemap from it, reported written with the request's version.
 *
 * A request waits while its LUTs are not built with the current pipelines or
 * box_gpu_environment_ready fails, and is dropped when its cubemap or its LUTs are gone.
 *
 * @param gpu The backend
 * @param packet The packet
 */
void box_gpu_atmosphere_environment(
    box_gpu_t *gpu,
    const box_render_packet_t *packet);

/** Record the sky view and then the aerial perspective pass of a view whose scene has built
 * atmosphere LUTs, before its forward pass, and the fog in scatter color when it has a
 * HeightFog whose atmosphere is that of its scene; other views record nothing.
 *
 * A view whose uniforms and LUTs are those its passes last ran with records nothing either: its
 * sky view, aerial perspective and fog color still hold what the passes would write.
 *
 * @param gpu The backend
 * @param t The target
 * @param encoder The encoder of the frame
 * @param packet The packet
 * @param v The view
 */
void box_gpu_atmosphere_view(
    box_gpu_t *gpu,
    const box_gpu_target_t *t,
    WGPUCommandEncoder encoder,
    const box_render_packet_t *packet,
    const box_render_view_t *v);

/** Check whether a view draws the sky and applies the aerial perspective in this packet: it
 * has LightSettings.atmosphere and its scene has built atmosphere LUTs, so
 * box_gpu_atmosphere_view records its passes.
 *
 * @param gpu The backend
 * @param v The view
 * @return Whether the view renders its atmosphere
 */
bool box_gpu_atmosphere_sky(
    box_gpu_t *gpu,
    const box_render_view_t *v);

/** Check whether the HeightFog of a view takes its in scatter color from the atmosphere the
 * view renders, which box_gpu_atmosphere_view then writes in this packet.
 *
 * @param gpu The backend
 * @param v The view
 * @return Whether the view has such a fog
 */
bool box_gpu_atmosphere_fogs(
    box_gpu_t *gpu,
    const box_render_view_t *v);

/** Get the fog in scatter color of a view in a target: a 2x1 image of the ambient and the glow
 * toward the main light of the atmosphere, written by box_gpu_atmosphere_view in this packet
 * for a view that renders its atmosphere and has a HeightFog that refers to it.
 *
 * @param gpu The backend
 * @param t The target
 * @param packet The packet
 * @param v The view
 * @return The image, NULL when the view has none in this packet
 */
WGPUTexture box_gpu_atmosphere_fog(
    box_gpu_t *gpu,
    const box_gpu_target_t *t,
    const box_render_packet_t *packet,
    const box_render_view_t *v);

/** Write the aerial perspective uniforms of a view, zero when it does not render its
 * atmosphere.
 *
 * @param gpu The backend
 * @param v The view
 * @param u The uniforms of the view
 */
void box_gpu_atmosphere_uniforms(
    box_gpu_t *gpu,
    const box_render_view_t *v,
    box_gpu_view_uniforms_t *u);

/** Write the aerial perspective volume and its sampler as bindings 9 and 10 of the forward
 * pass: the volume of the view in a target after box_gpu_atmosphere_view, else a placeholder.
 *
 * @param gpu The backend
 * @param t The target, NULL for the placeholder
 * @param v The view
 * @param out Receives the two entries
 */
void box_gpu_atmosphere_bindings(
    box_gpu_t *gpu,
    const box_gpu_target_t *t,
    const box_render_view_t *v,
    WGPUBindGroupEntry *out);

/** Record the sky of a view that renders its atmosphere into its forward pass: a fullscreen
 * triangle at the far plane, depth 0 compared with equal and not written, so only the pixels
 * no geometry covered sample the sky view LUT. Replaces the bind group at 0.
 *
 * @param gpu The backend
 * @param t The target
 * @param pass The render pass of the view
 * @param format The format of the color target
 * @param v The view
 * @return Whether the sky was drawn
 */
bool box_gpu_atmosphere_draw_sky(
    box_gpu_t *gpu,
    const box_gpu_target_t *t,
    WGPURenderPassEncoder pass,
    WGPUTextureFormat format,
    const box_render_view_t *v);

/** Get the transmittance or multiple scattering LUT of an atmosphere.
 *
 * @param gpu The backend
 * @param handle Handle of the atmosphere
 * @param lut BOX_RENDER_ATMOS_TRANSMITTANCE or BOX_RENDER_ATMOS_MULTI
 * @return The texture of the LUT, NULL until it is built
 */
WGPUTexture box_gpu_atmosphere_lut(
    box_gpu_t *gpu,
    uint32_t handle,
    box_render_atmos_pass_t lut);

/** Release the sky view and aerial perspective of the views the targets of a packet did not
 * render with an atmosphere.
 *
 * @param gpu The backend
 * @param packet The packet
 */
void box_gpu_atmosphere_sweep(
    box_gpu_t *gpu,
    const box_render_packet_t *packet);

/** Get the LUTs of an atmosphere that are built, for a pass that samples them.
 *
 * @param gpu The backend
 * @param handle Handle of the BOX_RENDER_ATMOSPHERE
 * @param transmittance Receives the view of the transmittance LUT
 * @param multi Receives the view of the multi scattering LUT
 * @param sampler Receives the linear clamp sampler of the LUTs
 * @return Whether the LUTs exist and are built with the current shader
 */
bool box_gpu_atmosphere_luts(
    box_gpu_t *gpu,
    uint32_t handle,
    WGPUTextureView *transmittance,
    WGPUTextureView *multi,
    WGPUSampler *sampler);

/** Get the transmittance and sky irradiance LUTs of an atmosphere that is built, for a copy of
 * them.
 *
 * @param gpu The backend
 * @param handle Handle of the BOX_RENDER_ATMOSPHERE
 * @param texture Receives the transmittance LUT, BOX_RENDER_ATMOS_TRANSMITTANCE_WIDTH by
 * BOX_RENDER_ATMOS_TRANSMITTANCE_HEIGHT RGBA16Float texels
 * @param irradiance Receives the sky irradiance LUT, BOX_RENDER_ATMOS_IRRADIANCE_WIDTH by
 * BOX_RENDER_ATMOS_IRRADIANCE_HEIGHT RGBA16Float texels
 * @param builds Receives how often the LUTs were built, which changes with every build
 * @return Whether the LUTs exist and are built with the current shader
 */
bool box_gpu_atmosphere_transmittance(
    box_gpu_t *gpu,
    uint32_t handle,
    WGPUTexture *texture,
    WGPUTexture *irradiance,
    int32_t *builds);

/** Write the planet light table of a packet, a PlanetLight of planet_light.wgsl per slot, and copy
 * the transmittance and sky irradiance LUTs of each planet into its LUT array layer when they were
 * rebuilt or its slot changed, after the LUTs are built and before the targets.
 *
 * A planet whose LUTs are not built leaves its slot empty: its meshes are lit as without it.
 *
 * @param gpu The backend
 * @param packet The packet
 */
void box_gpu_planet_lights_prepare(
    box_gpu_t *gpu,
    const box_render_packet_t *packet);

/** Write the planet light bindings of the view group: the table at BOX_GPU_PLANET_LIGHTS_BINDING
 * and the LUT array, a read only storage texture of the transmittance and sky irradiance LUT of
 * each slot, at BOX_GPU_PLANET_LUTS_BINDING; a 1 layer placeholder before any planet.
 *
 * @param gpu The backend
 * @param out Receives the two entries
 */
void box_gpu_planet_lights_bindings(
    box_gpu_t *gpu,
    WGPUBindGroupEntry *out);

/** Create the layouts of the planet atmosphere shell draws, after the view layout.
 *
 * @param gpu The backend
 */
void box_gpu_planets_init(
    box_gpu_t *gpu);

/** Release the pipelines, layouts and buffer of the planet atmosphere shell draws.
 *
 * @param gpu The backend
 */
void box_gpu_planets_fini(
    box_gpu_t *gpu);

/** Start the planet shell draws of a packet, which fill the buffer of the draws from its start.
 *
 * @param gpu The backend
 */
void box_gpu_planets_begin(
    box_gpu_t *gpu);

/** Check whether a view draws planet atmosphere shells: it has records and the shader is
 * compiled, so its forward pass splits around them.
 *
 * @param gpu The backend
 * @param v The view
 * @return Whether the view draws its planet shells in this frame
 */
bool box_gpu_planets_ready(
    box_gpu_t *gpu,
    const box_render_view_t *v);

/** Record the planet atmosphere shells of a view, one draw per planet back to front, skipping
 * a planet whose LUTs are not built. Replaces the pipeline and the bind group at 1.
 *
 * @param gpu The backend
 * @param pass The render pass of the view, which reads its depth, with the bind group of the
 * view at 0
 * @param format The format of the color target
 * @param packet The packet, which holds the records
 * @param v The view
 * @param depth The depth of the view, read only in the pass
 * @return Whether a shell was drawn
 */
bool box_gpu_planets_draw(
    box_gpu_t *gpu,
    WGPURenderPassEncoder pass,
    WGPUTextureFormat format,
    const box_render_packet_t *packet,
    const box_render_view_t *v,
    WGPUTextureView depth);

/** Create the layouts of the star field draws, after the view layout.
 *
 * @param gpu The backend
 */
void box_gpu_star_fields_init(
    box_gpu_t *gpu);

/** Release the pipelines, layouts and buffer of the star field draws.
 *
 * @param gpu The backend
 */
void box_gpu_star_fields_fini(
    box_gpu_t *gpu);

/** Start the star field draws of a packet, which fill the buffer of the draws from its start.
 *
 * @param gpu The backend
 */
void box_gpu_star_fields_begin(
    box_gpu_t *gpu);

/** Check whether a view draws star fields: it has records and the shader is compiled.
 *
 * @param gpu The backend
 * @param v The view
 * @return Whether the view draws its star fields in this frame
 */
bool box_gpu_star_fields_ready(
    box_gpu_t *gpu,
    const box_render_view_t *v);

/** Record the star fields of a view, one instanced draw of a quad per star for each field, where
 * the depth of the pass is still the clear value. Replaces the pipeline and the bind group at 1.
 *
 * @param gpu The backend
 * @param pass The render pass of the view, with the bind group of the view at 0
 * @param format The format of the color target
 * @param packet The packet, which holds the records
 * @param v The view
 * @return Whether the pipeline of the fields was bound, so the pipeline and the group at 1
 * bound before are not
 */
bool box_gpu_star_fields_draw(
    box_gpu_t *gpu,
    WGPURenderPassEncoder pass,
    WGPUTextureFormat format,
    const box_render_packet_t *packet,
    const box_render_view_t *v);

#endif

#endif
