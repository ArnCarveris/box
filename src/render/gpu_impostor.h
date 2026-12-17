/**
 * @file render/gpu_impostor.h
 * @brief Impostor atlases of the webgpu backend.
 */

#ifndef BOX_RENDER_GPU_IMPOSTOR_H
#define BOX_RENDER_GPU_IMPOSTOR_H

#include "gpu.h"

#ifdef BOX_RENDER_WGPU

/** Copy the impostor frames the targets of a packet rendered into their atlases, dilating covered
 * texel colors, generate the mips of atlases a bake finished and write the atlases it reads.
 *
 * @param gpu The backend
 * @param packet The packet, after its targets rendered
 */
void box_gpu_impostor_render(
    box_gpu_t *gpu,
    const box_render_packet_t *packet);

/** Release the impostor pipelines.
 *
 * @param gpu The backend
 */
void box_gpu_impostor_fini(
    box_gpu_t *gpu);

#endif

#endif
