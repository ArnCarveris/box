/**
 * @file render/gpu_impostor.h
 * @brief Impostor atlases of the webgpu backend.
 */

#ifndef BOX_RENDER_GPU_IMPOSTOR_H
#define BOX_RENDER_GPU_IMPOSTOR_H

#include "gpu.h"

#ifdef BOX_RENDER_WGPU

/** Copy the frames of the impostors of a packet that its targets rendered into their atlases,
 * dilating the colors of the covered texels, generate the mips of the atlases a bake finished,
 * and write the atlases the packet reads. A frame whose shader or pipeline does not exist yet
 * keeps its image until a later packet copies it.
 *
 * @param gpu The backend
 * @param packet The packet, after its targets rendered
 */
void box_gpu_impostor_render(
    box_gpu_t *gpu,
    const box_render_packet_t *packet);

/** Release the frames of the impostors that wait for their copy and the impostor pipelines.
 *
 * @param gpu The backend
 */
void box_gpu_impostor_fini(
    box_gpu_t *gpu);

#endif

#endif
