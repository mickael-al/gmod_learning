#ifndef GMOD_LEARNING_MENU_API_H
#define GMOD_LEARNING_MENU_API_H

#ifdef TF2_MENU_BUILD
#define TF2_MENU_API __declspec(dllexport)
#else
#define TF2_MENU_API __declspec(dllimport)
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* Opens the standalone menu and returns when its window is closed. */
TF2_MENU_API int tf2_menu_show(int show_command);

#ifdef __cplusplus
}
#endif

#endif
