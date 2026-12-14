/**
 * @file main.c
 * @brief Runs a box world in the browser with the settings of the command line.
 */

#include <box.h>

/** Run the box world with the settings of the command line.
 *
 * @param argc Argument count
 * @param argv Argument array
 * @return 0 when the run completed, BOX_APP_REFUSED when the load guard refused it, else 1
 */
int main(
    int argc,
    char *argv[])
{
    return box_app_main(argc, argv, NULL);
}
