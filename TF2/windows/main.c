#if !defined(_WIN64) || defined(__CYGWIN__) || (!defined(__x86_64__) && !defined(_M_X64))
#error "This target requires a native Windows x64 compiler (for example MSYS2 UCRT64)."
#endif

#include <stdlib.h>

#define NK_INCLUDE_FIXED_TYPES
#define NK_INCLUDE_DEFAULT_ALLOCATOR
#define NK_IMPLEMENTATION
#include "nuklear.h"

#define NK_GDI_IMPLEMENTATION
#include "nuklear_gdi.h"

static BOOL renderer_ready;

static LRESULT CALLBACK window_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam)
{
    switch (message)
    {
    case WM_CLOSE:
    case WM_DESTROY:
        PostQuitMessage(0);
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

int WINAPI WinMain(HINSTANCE instance, HINSTANCE previous, LPSTR command, int show_command)
{
    (void)previous;
    (void)command;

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

    const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    enum { client_width = 360, client_height = 115 };
    RECT window_rect = {0, 0, client_width, client_height};
    if (!AdjustWindowRect(&window_rect, style, FALSE))
    {
        return report_error(L"Impossible de calculer la taille de la fenetre.");
    }

    HWND window = CreateWindowExW(0, class_name, L"TF2 - Menu autonome", style, CW_USEDEFAULT, CW_USEDEFAULT,
        window_rect.right - window_rect.left, window_rect.bottom - window_rect.top, NULL, NULL, instance, NULL);
    if (!window)
    {
        return report_error(L"Impossible de creer la fenetre.");
    }

    HDC window_dc = GetDC(window);
    if (!window_dc)
    {
        DestroyWindow(window);
        return report_error(L"Impossible d'ouvrir le contexte graphique GDI.");
    }

    GdiFont* font = nk_gdifont_create("Segoe UI", 17);
    if (!font)
    {
        ReleaseDC(window, window_dc);
        DestroyWindow(window);
        return report_error(L"Impossible de creer la police.");
    }

    struct nk_context* context = nk_gdi_init(font, window_dc, client_width, client_height);
    if (!context)
    {
        nk_gdifont_del(font);
        ReleaseDC(window, window_dc);
        DestroyWindow(window);
        return report_error(L"Impossible d'initialiser Nuklear.");
    }

    renderer_ready = TRUE;
    ShowWindow(window, show_command);
    draw_menu(window, context);

    MSG message;
    BOOL result;
    while ((result = GetMessageW(&message, NULL, 0, 0)) > 0)
    {
        nk_input_begin(context);
        TranslateMessage(&message);
        DispatchMessageW(&message);
        nk_input_end(context);

        if (!IsIconic(window))
        {
            draw_menu(window, context);
        }
    }

    renderer_ready = FALSE;
    nk_gdi_shutdown();
    nk_gdifont_del(font);
    ReleaseDC(window, window_dc);
    DestroyWindow(window);

    return result < 0 ? EXIT_FAILURE : EXIT_SUCCESS;
}
