/**
 * @file surface/x11.c
 * @brief X11 handles of glfw windows, apart from the box headers whose names Xlib also uses.
 */

#if defined(__linux__) && defined(BOX_PLATFORM_GLFW)

#define GLFW_INCLUDE_NONE
#define GLFW_EXPOSE_NATIVE_X11
#include <GLFW/glfw3.h>
#include <GLFW/glfw3native.h>
#include <stdint.h>

/** Get the X11 display glfw is connected to.
 *
 * @return The Display
 */
void* box_x11_display(void)
{
    return glfwGetX11Display();
}

/** Get the X11 window of a glfw window.
 *
 * @param window The glfw window
 * @return The window id
 */
uint64_t box_x11_window(
    void *window)
{
    return (uint64_t)glfwGetX11Window(window);
}

#else
typedef int box_x11_unused_t;
#endif
