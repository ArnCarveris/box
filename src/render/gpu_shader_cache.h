/**
 * @file render/gpu_shader_cache.h
 * @brief Removal of the shader cache the OS keeps of the shaders of the webgpu backend.
 *
 * Kept apart from gpu.h, as the frameworks of macOS it uses declare types that box declares too.
 */

#ifndef BOX_RENDER_GPU_SHADER_CACHE_H
#define BOX_RENDER_GPU_SHADER_CACHE_H

/** Remove the shader cache of the OS, so the shaders compiled after it compile from scratch.
 *
 * On macOS this is the Metal shader cache of the process, in the user cache folder or in the
 * folder of its bundle there; other platforms are not implemented and log a warning.
 */
void box_gpu_shader_cache_clear(void);

#endif
