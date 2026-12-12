/**
 * @file app/clock.h
 * @brief The wall clock and the CPU time of the process, read by every module that times work.
 */

#ifndef BOX_APP_CLOCK_H
#define BOX_APP_CLOCK_H

#include <box.h>

/** Read the CPU time the process has used on all of its threads.
 *
 * @return User plus system seconds, 0 in the browser, which has no process CPU time
 */
double box_app_cpu_time(void);

/** Read the wall clock, the clock of ecs_os_get_time that the frame loop measures with.
 *
 * @return Seconds since an arbitrary epoch
 */
double box_app_wall_time(void);

#endif
