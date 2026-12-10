/**
 * @file surface/window.c
 * @brief glfw windows with a CAMetalLayer that the webgpu backend presents to.
 *
 * glfw requires the main thread, so windows are opened, polled and closed by systems and
 * hooks; only the layer is handed to the render thread. A window sends its input events, stamped
 * with its surface, to the world that opened it; in the browser the canvas does.
 */

#include "surface.h"
#include "../input/platform.h"

#ifdef BOX_PLATFORM_GLFW

#define GLFW_INCLUDE_NONE
#if defined(_WIN32)
#define GLFW_EXPOSE_NATIVE_WIN32
#elif !defined(__linux__)
#define GLFW_EXPOSE_NATIVE_COCOA
#endif
#include <GLFW/glfw3.h>
#ifdef __linux__
uint64_t box_x11_window(void *window);
#else
#include <GLFW/glfw3native.h>
#endif
#if !defined(_WIN32) && !defined(__linux__)
#include <objc/message.h>
#include <objc/runtime.h>
#endif
#include <stdlib.h>
#include <string.h>

/** Seconds after which the refresh rate of a window is read again without a move or a change
 * of the monitors, so a changed display mode is noticed */
#define BOX_WINDOW_REFRESH_RECHECK (2.0)

/** A glfw window and its layer */
struct box_window_t {
    GLFWwindow *window;               /**< The glfw window */
    void *layer;                      /**< CAMetalLayer of the content view, on Windows the
                                       *   HWND of the window */
    box_input_glfw_target_t input;    /**< World and surface the input events go to */
    float refresh;                    /**< Refresh rate of the display when last read */
    int32_t refresh_moves;            /**< box_window_moves at the last read, -1 never */
    double refresh_time;              /**< glfw time when the refresh rate was read */
    uint32_t id;                      /**< Id of the window, unique in the process */
};

/** Windows open in the process, glfw terminates when the last one closes */
static int32_t box_window_count = 0;

/** Moves and resizes of windows and changes of the monitors, which may change the display a
 * window is on */
static int32_t box_window_moves = 0;

/** Id of the window that was opened last */
static uint32_t box_window_last_id = 0;

/** Count a move of a window.
 *
 * @param window The glfw window
 * @param x Left edge in screen coordinates
 * @param y Top edge in screen coordinates
 */
static void box_window_moved(
    GLFWwindow *window,
    int x,
    int y)
{
    (void)window;
    (void)x;
    (void)y;
    box_window_moves ++;
}

/** Count a monitor that was connected or disconnected.
 *
 * @param monitor The monitor
 * @param event GLFW_CONNECTED or GLFW_DISCONNECTED
 */
static void box_window_monitor(
    GLFWmonitor *monitor,
    int event)
{
    (void)monitor;
    (void)event;
    box_window_moves ++;
}

/** Report a glfw error.
 *
 * @param code Error code
 * @param message Error text
 */
static void box_window_error(
    int code,
    const char *message)
{
    ecs_err("glfw error %d: %s", code, message);
}

#ifdef _WIN32
/** Get what webgpu presents a window with on Windows.
 *
 * @param window The glfw window
 * @return The HWND of the window
 */
static void* box_window_metal_layer(
    GLFWwindow *window)
{
    return (void*)glfwGetWin32Window(window);
}
#elif defined(__linux__)
/** Get what webgpu presents a window with on Linux.
 *
 * @param window The glfw window
 * @return The X11 window id
 */
static void* box_window_metal_layer(
    GLFWwindow *window)
{
    return (void*)(uintptr_t)box_x11_window(window);
}
#else
/** Give the content view of a window a CAMetalLayer.
 *
 * @param window The glfw window
 * @return The layer
 */
static void* box_window_metal_layer(
    GLFWwindow *window)
{
    id view = glfwGetCocoaView(window);
    id ns_window = glfwGetCocoaWindow(window);
    id layer = ((id (*)(Class, SEL))objc_msgSend)(
        objc_getClass("CAMetalLayer"), sel_registerName("layer"));
    double scale = ((double (*)(id, SEL))objc_msgSend)(
        ns_window, sel_registerName("backingScaleFactor"));
    ((void (*)(id, SEL, double))objc_msgSend)(
        layer, sel_registerName("setContentsScale:"), scale);
    ((void (*)(id, SEL, BOOL))objc_msgSend)(view, sel_registerName("setWantsLayer:"), YES);
    ((void (*)(id, SEL, id))objc_msgSend)(view, sel_registerName("setLayer:"), layer);

    return (void*)layer;
}
#endif

box_window_t* box_window_new(
    ecs_world_t *world,
    ecs_entity_t surface,
    int32_t width,
    int32_t height,
    const char *title)
{
    box_window_t *result = NULL;
    GLFWwindow *window;
    const char *headless_only = getenv("BOX_HEADLESS_ONLY");
    if (headless_only && headless_only[0] && strcmp(headless_only, "0")) {
        ecs_fatal("cannot open window '%s' (%dx%d): BOX_HEADLESS_ONLY is set",
            title ? title : "", width, height);
        ecs_os_abort();
    }

    glfwSetErrorCallback(box_window_error);
    if (!box_window_count && !glfwInit()) {
        ecs_err("cannot initialize glfw");
        goto done;
    }

    glfwSetMonitorCallback(box_window_monitor);

    glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
    window = glfwCreateWindow(width, height, title, NULL, NULL);
    if (!window) {
        if (!box_window_count) {
            glfwTerminate();
        }

        goto done;
    }

    result = ecs_os_calloc_t(box_window_t);
    result->window = window;
    result->layer = box_window_metal_layer(window);
    result->refresh_moves = -1;
    result->id = ++ box_window_last_id;
    glfwSetWindowPosCallback(window, box_window_moved);
    box_window_count ++;
    result->input.world = ECS_CONST_CAST(ecs_world_t*, ecs_get_world(world));
    result->input.surface = surface;
    box_input_glfw_attach(&result->input, window);
    ecs_trace("opened window '%s' (%dx%d)", title ? title : "", width, height);
done:
    return result;
}

void box_window_free(
    box_window_t *window)
{
    box_input_glfw_detach(window->window);
    glfwDestroyWindow(window->window);
    ecs_os_free(window);
    box_window_count --;
    if (!box_window_count) {
        glfwTerminate();
    }
}

void box_window_retire(
    box_window_t *window)
{
    window->input.surface = 0;
}

void box_window_adopt(
    box_window_t *window,
    ecs_world_t *world,
    ecs_entity_t surface)
{
    window->input.world = ECS_CONST_CAST(ecs_world_t*, ecs_get_world(world));
    window->input.surface = surface;
}

uint32_t box_window_id(
    box_window_t *window)
{
    return window->id;
}

void box_window_position(
    box_window_t *window,
    int32_t *x,
    int32_t *y)
{
    int wx = 0, wy = 0;
    glfwGetWindowPos(window->window, &wx, &wy);
    *x = wx;
    *y = wy;
}

void box_window_poll(void)
{
    if (box_window_count) {
        glfwPollEvents();
    }
}

void box_window_measure(
    box_window_t *window,
    int32_t *width,
    int32_t *height,
    int32_t *point_width,
    int32_t *point_height)
{
    int w = 0, h = 0, pw = 0, ph = 0;
    glfwGetFramebufferSize(window->window, &w, &h);
    glfwGetWindowSize(window->window, &pw, &ph);
    *width = w;
    *height = h;
    *point_width = pw;
    *point_height = ph;
}

void box_window_resize(
    box_window_t *window,
    int32_t width,
    int32_t height)
{
    glfwSetWindowSize(window->window, width, height);
    box_window_moves ++;
}

void* box_window_layer(
    box_window_t *window)
{
    return window->layer;
}

/** Read the refresh rate of the monitor under the center of a window from glfw.
 *
 * @param window The window
 * @return Refresh rate in Hz, 0 when unknown
 */
static float box_window_read_refresh(
    box_window_t *window)
{
    int count = 0, x = 0, y = 0, w = 0, h = 0, i;
    GLFWmonitor **monitors = glfwGetMonitors(&count);
    GLFWmonitor *monitor = glfwGetPrimaryMonitor();
    const GLFWvidmode *mode;
    glfwGetWindowPos(window->window, &x, &y);
    glfwGetWindowSize(window->window, &w, &h);
    for (i = 0; i < count; i ++) {
        int mx = 0, my = 0;
        const GLFWvidmode *m = glfwGetVideoMode(monitors[i]);
        glfwGetMonitorPos(monitors[i], &mx, &my);
        if (m && x + w / 2 >= mx && x + w / 2 < mx + m->width &&
            y + h / 2 >= my && y + h / 2 < my + m->height)
        {
            monitor = monitors[i];
            break;
        }
    }

    mode = monitor ? glfwGetVideoMode(monitor) : NULL;

    return mode ? (float)mode->refreshRate : 0;
}

float box_window_refresh(
    box_window_t *window)
{
    double now = glfwGetTime();
    if (window->refresh_moves != box_window_moves ||
        now - window->refresh_time >= BOX_WINDOW_REFRESH_RECHECK)
    {
        window->refresh = box_window_read_refresh(window);
        window->refresh_moves = box_window_moves;
        window->refresh_time = now;
    }

    return window->refresh;
}

bool box_window_closed(
    box_window_t *window)
{
    return glfwWindowShouldClose(window->window) != 0;
}

#else

#ifdef __EMSCRIPTEN__

#include <emscripten/emscripten.h>

struct box_window_t {
    ecs_entity_t surface;   /**< Surface that presents to the canvas, 0 while it is retired */
    uint32_t id;            /**< Id of the window, unique in the process */
};

/** Id of the window that was opened last */
static uint32_t box_window_last_id = 0;

EM_JS(bool, box_window_canvas, (int32_t *out), {
    var c = typeof document !== 'undefined' ? document.querySelector('#canvas') : null;
    if (!c) {
        return false;
    }
    var ratio = window.devicePixelRatio || 1;
    var w = c.clientWidth;
    var h = c.clientHeight;
    HEAP32[out >> 2] = w;
    HEAP32[(out >> 2) + 1] = h;
    HEAP32[(out >> 2) + 2] = Math.round(w * ratio);
    HEAP32[(out >> 2) + 3] = Math.round(h * ratio);
    return true;
});

box_window_t* box_window_new(
    ecs_world_t *world,
    ecs_entity_t surface,
    int32_t width,
    int32_t height,
    const char *title)
{
    int32_t size[4];
    box_window_t *result = NULL;
    (void)width;
    (void)height;
    (void)title;
    box_input_web_attach(ECS_CONST_CAST(ecs_world_t*, ecs_get_world(world)), surface);
    if (box_window_canvas(size)) {
        result = ecs_os_calloc_t(box_window_t);
        result->surface = surface;
        result->id = ++ box_window_last_id;
    }

    return result;
}

void box_window_free(
    box_window_t *window)
{
    ecs_os_free(window);
}

void box_window_retire(
    box_window_t *window)
{
    window->surface = 0;
}

void box_window_adopt(
    box_window_t *window,
    ecs_world_t *world,
    ecs_entity_t surface)
{
    box_input_web_attach(ECS_CONST_CAST(ecs_world_t*, ecs_get_world(world)), surface);
    window->surface = surface;
}

uint32_t box_window_id(
    box_window_t *window)
{
    return window->id;
}

void box_window_measure(
    box_window_t *window,
    int32_t *width,
    int32_t *height,
    int32_t *point_width,
    int32_t *point_height)
{
    int32_t size[4] = {0};
    (void)window;
    box_window_canvas(size);
    *width = size[2];
    *height = size[3];
    *point_width = size[0];
    *point_height = size[1];
}

#else

box_window_t* box_window_new(
    ecs_world_t *world,
    ecs_entity_t surface,
    int32_t width,
    int32_t height,
    const char *title)
{
    (void)width;
    (void)height;
    (void)title;
    box_input_web_attach(ECS_CONST_CAST(ecs_world_t*, ecs_get_world(world)), surface);

    return NULL;
}

void box_window_free(
    box_window_t *window)
{
    (void)window;
}

void box_window_retire(
    box_window_t *window)
{
    (void)window;
}

void box_window_adopt(
    box_window_t *window,
    ecs_world_t *world,
    ecs_entity_t surface)
{
    (void)window;
    (void)world;
    (void)surface;
}

uint32_t box_window_id(
    box_window_t *window)
{
    (void)window;

    return 0;
}

void box_window_measure(
    box_window_t *window,
    int32_t *width,
    int32_t *height,
    int32_t *point_width,
    int32_t *point_height)
{
    (void)window;
    *width = 0;
    *height = 0;
    *point_width = 0;
    *point_height = 0;
}

#endif

void box_window_poll(void)
{
}

void box_window_position(
    box_window_t *window,
    int32_t *x,
    int32_t *y)
{
    (void)window;
    *x = 0;
    *y = 0;
}

void box_window_resize(
    box_window_t *window,
    int32_t width,
    int32_t height)
{
    (void)window;
    (void)width;
    (void)height;
}

void* box_window_layer(
    box_window_t *window)
{
    (void)window;

    return NULL;
}

float box_window_refresh(
    box_window_t *window)
{
    (void)window;

    return 0;
}

bool box_window_closed(
    box_window_t *window)
{
    (void)window;

    return false;
}

#endif
