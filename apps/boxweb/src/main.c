/**
 * @file main.c
 * @brief Runs a box world in the browser with the settings of the command line.
 */

#include <box.h>

int main(
    int argc,
    char *argv[])
{
    ecs_world_t *world = ecs_init();
    int result = 0;

    ECS_IMPORT(world, Box);

    result = box_app_parse(world, argc, argv);
    if (!result && !ecs_singleton_get(world, App)->help) {
        result = box_app_run(world);
    }

    ecs_fini(world);

    return result == BOX_APP_REFUSED ? BOX_APP_REFUSED : (result ? 1 : 0);
}
