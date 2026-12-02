/**
 * @file main.c
 * @brief Runs the bunny hopper game with the settings of the command line.
 */

#include "game.h"

/** Run the bunny hopper game with the settings of the command line.
 *
 * @param argc Argument count
 * @param argv Argument array
 * @return 0 when the run completed, BOX_APP_REFUSED when the load guard refused it, else 1
 */
int main(
    int argc,
    char *argv[])
{
    return box_app_main(argc, argv, &(box_app_main_desc_t){
        .module = BunnyhopperImport, .module_name = "Bunnyhopper", .scene = BUNNYHOPPER_SCENE
    });
}
