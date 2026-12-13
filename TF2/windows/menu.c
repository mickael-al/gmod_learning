#if !defined(_WIN64) || defined(__CYGWIN__) || (!defined(__x86_64__) && !defined(_M_X64))
#error "This target requires a native Windows x64 compiler (for example MSYS2 UCRT64)."
#endif

#include <stdlib.h>
#include "menu_api.h"

#define NK_INCLUDE_FIXED_TYPES
#define NK_INCLUDE_DEFAULT_ALLOCATOR
#define NK_IMPLEMENTATION
#include "nuklear.h"

#define NK_GDI_IMPLEMENTATION
#include "nuklear_gdi.h"

static BOOL renderer_ready;
static BOOL close_requested;
static LONG menu_running;

static LRESULT CALLBACK window_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam)
{
    switch (message)
    {
    case WM_CLOSE:
    case WM_DESTROY:
        close_requested = TRUE;
        return 0;
    case WM_SIZE:
        if (wparam == SIZE_MINIMIZED)
        {
            return 0;
        }
        break;
    }

    if (renderer_ready && nk_gdi_handle_event(window, message, wparam, lparam))
    {
        return 0;
    }

    return DefWindowProcW(window, message, wparam, lparam);
}

static void draw_menu(HWND window, struct nk_context* context)
{
    RECT area;
    GetClientRect(window, &area);
    const struct nk_rect bounds = nk_rect(0.0f, 0.0f, (float)area.right, (float)area.bottom);

    if (nk_begin(context, "Menu", bounds, NK_WINDOW_BORDER))
    {
        nk_layout_row_dynamic(context, 28.0f, 1);
        nk_label(context, "Menu Nuklear - Windows x64", NK_TEXT_LEFT);
        if (nk_button_label(context, "Fermer"))
        {
            PostMessageW(window, WM_CLOSE, 0, 0);
        }
    }

    nk_end(context);
    nk_gdi_render(nk_rgb(30, 30, 30));
}

static int report_error(const wchar_t* message)
{
    MessageBoxW(NULL, message, L"Menu TF2", MB_OK | MB_ICONERROR);
    return EXIT_FAILURE;
}

static int show_menu_window(int show_command)
{
    HINSTANCE instance = GetModuleHandleW(NULL);
    const wchar_t class_name[] = L"GmodLearningMenuWin64";
    WNDCLASSW window_class = {0};
    window_class.style = CS_OWNDC;
    window_class.lpfnWndProc = window_proc;
    window_class.hInstance = instance;
    window_class.hCursor = LoadCursor(NULL, IDC_ARROW);
    window_class.lpszClassName = class_name;
    if (!RegisterClassW(&window_class))
    {
        return report_error(L"Impossible d'enregistrer la fenetre.");
    }

    HWND window = NULL;
    HDC window_dc = NULL;
    GdiFont* font = NULL;
    struct nk_context* context = NULL;
    const wchar_t* error = NULL;
    BOOL forward_quit = FALSE;
    int quit_code = 0;
    close_requested = FALSE;

    const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    enum { client_width = 360, client_height = 115 };
    RECT window_rect = {0, 0, client_width, client_height};
    if (!AdjustWindowRect(&window_rect, style, FALSE))
    {
        error = L"Impossible de calculer la taille de la fenetre.";
        goto cleanup;
    }

    window = CreateWindowExW(0, class_name, L"TF2 - Menu autonome", style, CW_USEDEFAULT, CW_USEDEFAULT,
        window_rect.right - window_rect.left, window_rect.bottom - window_rect.top, NULL, NULL, instance, NULL);
    if (!window)
    {
        error = L"Impossible de creer la fenetre.";
        goto cleanup;
    }

    window_dc = GetDC(window);
    if (!window_dc)
    {
        error = L"Impossible d'ouvrir le contexte graphique GDI.";
        goto cleanup;
    }

    font = nk_gdifont_create("Segoe UI", 17);
    if (!font)
    {
        error = L"Impossible de creer la police.";
        goto cleanup;
    }

    context = nk_gdi_init(font, window_dc, client_width, client_height);
    if (!context)
    {
        error = L"Impossible d'initialiser Nuklear.";
        goto cleanup;
    }

    renderer_ready = TRUE;
    ShowWindow(window, show_command);
    draw_menu(window, context);

    MSG message;
    while (!close_requested)
    {
        const BOOL result = GetMessageW(&message, window, 0, 0);
        if (result == -1)
        {
            error = L"Impossible de lire les messages de la fenetre.";
            break;
        }
        if (result == 0)
        {
            forward_quit = TRUE;
            quit_code = (int)message.wParam;
            break;
        }

        nk_input_begin(context);
        TranslateMessage(&message);
        DispatchMessageW(&message);
        nk_input_end(context);

        if (!close_requested && !IsIconic(window))
        {
            draw_menu(window, context);
        }
    }

cleanup:
    renderer_ready = FALSE;
    if (context)
    {
        nk_gdi_shutdown();
    }
    nk_gdifont_del(font);
    if (window_dc)
    {
        ReleaseDC(window, window_dc);
    }
    if (window)
    {
        DestroyWindow(window);
    }
    UnregisterClassW(class_name, instance);
    if (forward_quit)
    {
        PostQuitMessage(quit_code);
    }

    return error ? report_error(error) : EXIT_SUCCESS;
}

int tf2_menu_show(int show_command)
{
    if (InterlockedCompareExchange(&menu_running, 1, 0) != 0)
    {
        return EXIT_FAILURE;
    }

    const int result = show_menu_window(show_command);
    InterlockedExchange(&menu_running, 0);
    return result;
}
