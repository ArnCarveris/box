/**
 * @file box.c
 * @brief Imports all modules of the box module.
 */

#include <box.h>
#include "jobs/jobs.h"

#if defined(__APPLE__) || defined(__GLIBC__) || defined(_WIN32)
#define BOX_CRASH_HANDLER
#include <signal.h>
#include <stdlib.h>
#ifdef _WIN32
#include <stdio.h>
#else
#define BOX_CRASH_FRAMES (64)
#include <execinfo.h>
#include <string.h>
#include <unistd.h>
#ifdef __APPLE__
#include <sys/ucontext.h>
#include <mach/thread_status.h>
#endif
#endif

static const char *const box_crash_messages[] = {
    [SIGABRT] = "Box: SIGABRT\n",
    [SIGFPE] = "Box: SIGFPE\n",
    [SIGILL] = "Box: SIGILL\n",
    [SIGSEGV] = "Box: SIGSEGV\n",
#ifndef _WIN32
    [SIGBUS] = "Box: SIGBUS\n",
    [SIGTRAP] = "Box: SIGTRAP\n",
#endif
};

#ifdef _WIN32
ECS_NORETURN static void box_crash_handler(
    int sig)
{
    signal(sig, SIG_DFL);
    fputs(box_crash_messages[sig], stderr);
    flecs_dump_backtrace(stderr);
    fflush(stderr);
    raise(sig);
    _Exit(128 + sig);
}
#else
ECS_NORETURN static void box_crash_handler(
    int sig,
    siginfo_t *info,
    void *ctx)
{
    (void)info;
    signal(sig, SIG_DFL);
    const char *message = box_crash_messages[sig];
    ssize_t written = write(STDERR_FILENO, message, strlen(message));
    (void)written;

    void *frames[BOX_CRASH_FRAMES];
#if defined(__APPLE__) && (defined(__arm64__) || defined(__x86_64__))
    ucontext_t *uc = ctx;
#ifdef __arm64__
    void *pc = (void*)arm_thread_state64_get_pc(uc->uc_mcontext->__ss);
    void *lr = (void*)arm_thread_state64_get_lr(uc->uc_mcontext->__ss);
    void *fp = (void*)arm_thread_state64_get_fp(uc->uc_mcontext->__ss);
#else
    void *pc = (void*)uc->uc_mcontext->__ss.__rip;
    void *lr = NULL;
    void *fp = (void*)uc->uc_mcontext->__ss.__rbp;
#endif
    void **trace = frames + 2;
    int count = backtrace_from_fp(fp, trace, BOX_CRASH_FRAMES - 2);
    if (lr && (!count || trace[0] != lr)) {
        *--trace = lr;
        count ++;
    }

    *--trace = pc;
    count ++;
#else
    (void)ctx;
    void **trace = frames;
    int count = backtrace(trace, BOX_CRASH_FRAMES);
#endif
    backtrace_symbols_fd(trace, count, STDERR_FILENO);
    raise(sig);
    _Exit(128 + sig);
}
#endif
#endif

/** Allocate zeroed memory for ecs_os_malloc.
 *
 * flecs script leaves the cache of the for loop slots of a template state uninitialized when it
 * allocates them, so a template that runs again can find the entity of the previous run in a
 * reused block and write through its freed entry. Zeroed memory makes the cache start empty.
 *
 * @param size Bytes to allocate
 * @return The memory, NULL when out of memory
 */
static void* box_os_malloc(
    ecs_size_t size)
{
    return ecs_os_api.calloc_(size);
}

void BoxImport(
    ecs_world_t *world)
{
#ifdef BOX_CRASH_HANDLER
#ifndef _WIN32
    struct sigaction action = {0};
    action.sa_sigaction = box_crash_handler;
    action.sa_flags = SA_SIGINFO | SA_NODEFER;
    sigemptyset(&action.sa_mask);
#ifdef __GLIBC__
    void *frame;
    backtrace(&frame, 1);
#endif
#endif

    int count = ECS_SIZEOF(box_crash_messages) / ECS_SIZEOF(box_crash_messages[0]);
    for (int sig = 1; sig < count; sig ++) {
        if (!box_crash_messages[sig]) {
            continue;
        }

#ifdef _WIN32
        void (*prev)(int) = signal(sig, box_crash_handler);
        if (prev != SIG_DFL && prev != SIG_ERR) {
            signal(sig, prev);
        }
#else
        struct sigaction prev;
        if (!sigaction(sig, NULL, &prev) && prev.sa_handler == SIG_DFL) {
            sigaction(sig, &action, NULL);
        }
#endif
    }
#endif

    ecs_os_api.malloc_ = box_os_malloc;
    ECS_IMPORT(world, FlecsScriptMath);
    ECS_IMPORT(world, BoxTask);
    ECS_IMPORT(world, BoxCurve);
    ECS_IMPORT(world, BoxAnimation);
    ECS_IMPORT(world, BoxTransform);
    ECS_IMPORT(world, BoxGeometry);
    ECS_IMPORT(world, BoxCamera);
    ECS_IMPORT(world, BoxSurface);
    ECS_IMPORT(world, BoxView);

    ECS_IMPORT(world, BoxEffects);
    ECS_IMPORT(world, BoxMaterial);
    ECS_IMPORT(world, BoxLight);
    ECS_IMPORT(world, BoxMovement);
    ECS_IMPORT(world, BoxPhysics);
    ECS_IMPORT(world, BoxLayout);
    ECS_IMPORT(world, BoxInput);
    ECS_IMPORT(world, BoxControllers);
    ECS_IMPORT(world, BoxApp);
    ECS_IMPORT(world, BoxAudio);
    ECS_IMPORT(world, BoxJobs);
    ECS_IMPORT(world, BoxTexture);
    ECS_IMPORT(world, BoxTerrain);
    ECS_IMPORT(world, BoxTiles);
    ECS_IMPORT(world, BoxMesh);
    ECS_IMPORT(world, BoxText);
    ECS_IMPORT(world, BoxRender);
    ECS_IMPORT(world, BoxGrass);
    ECS_IMPORT(world, BoxShader);
    ECS_IMPORT(world, BoxCommand);
    ECS_IMPORT(world, BoxPerf);
    ECS_IMPORT(world, BoxProjection);
    ECS_IMPORT(world, BoxSpatial);
    ECS_IMPORT(world, BoxPicking);
    ECS_IMPORT(world, BoxUi);
    ECS_IMPORT(world, BoxConsole);
    ECS_IMPORT(world, BoxFps);
    ECS_IMPORT(world, BoxStartup);
    ECS_IMPORT(world, BoxAtmosphere);
    ECS_IMPORT(world, BoxParticle);
    ECS_IMPORT(world, BoxTransition);
    ECS_IMPORT(world, BoxPortal);
    ECS_IMPORT(world, BoxStreaming);
    ECS_IMPORT(world, BoxInteraction);
    ECS_IMPORT(world, BoxWorld);
    ECS_IMPORT(world, BoxStd);
    ECS_IMPORT(world, BoxAsset);
    box_command_scripts_load(world);
}
