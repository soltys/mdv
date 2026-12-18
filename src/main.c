/* mdv's entry point; the application is app.c and the modules it lists. */
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include "app.h"

int main(int argc, char **argv)
{
    return app_main(argc, argv);
}
