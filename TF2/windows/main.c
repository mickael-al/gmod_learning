#include <windows.h>
#include "menu_api.h"

int WINAPI WinMain(HINSTANCE instance, HINSTANCE previous, LPSTR command, int show_command)
{
    (void)instance;
    (void)previous;
    (void)command;

    return tf2_menu_show(show_command);
}
