/**
 * @file audio/miniaudio_config.h
 * @brief The configuration of miniaudio that every file using it includes it with.
 *
 * Only the device API, for native.c, and the WAV and FLAC decoders, for decode.c, are compiled:
 * no engine, node graph, resource manager, encoders, MP3 or Vorbis. The web has no device IO
 * and no threads. miniaudio.c compiles the implementation once.
 */

#ifndef BOX_AUDIO_MINIAUDIO_CONFIG_H
#define BOX_AUDIO_MINIAUDIO_CONFIG_H

#include <flecs.h>

#define MA_NO_ENGINE
#define MA_NO_NODE_GRAPH
#define MA_NO_RESOURCE_MANAGER
#define MA_NO_ENCODING
#define MA_NO_GENERATION
#define MA_NO_MP3
#define MA_NO_VORBIS
#define MA_NO_NULL
#ifdef __EMSCRIPTEN__
#define MA_NO_DEVICE_IO
#define MA_NO_THREADING
#endif
#define MA_MALLOC(size) ecs_os_malloc((ecs_size_t)(size))
#define MA_REALLOC(ptr, size) ecs_os_realloc(ptr, (ecs_size_t)(size))
#define MA_FREE(ptr) ecs_os_free(ptr)
#include "vendor_begin.h"
#include <miniaudio.h>
#include "vendor_end.h"

#endif
