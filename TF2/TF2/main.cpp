#include "main.h"

DWORD WINAPI init(LPVOID lpparam)
{
	MessageBoxW(nullptr, L"[01] Je suis entré dans init()", L"Debug TF2", MB_OK);
	if (s::ready_to_blast())
	{
		MessageBoxW(nullptr, L"[02] Client prêt", L"Debug TF2", MB_OK);
		if (!s::setup_interfaces())
		{
			return FALSE;
		}
		MessageBoxW(nullptr, L"[03] Configuration des interfaces terminée", L"Debug TF2", MB_OK);
		s::setup_hooks();
		MessageBoxW(nullptr, L"[04] Initialisation terminée", L"Debug TF2", MB_OK);
	}
	else
	{
		MessageBoxW(nullptr, L"[E01] Le client n’est pas prêt", L"Debug TF2", MB_OK);
	}

	return TRUE;

}

BOOL WINAPI DllMain(
	_In_      HINSTANCE hinstdll,
	_In_      DWORD     fdwreason,
	_In_opt_  LPVOID    lpvreserved)
{
	switch (fdwreason) {
	case DLL_PROCESS_ATTACH:
		DisableThreadLibraryCalls(hinstdll);
		CreateThread(nullptr, 0, init, hinstdll, 0, nullptr);
		return TRUE;
	case DLL_PROCESS_DETACH:
		FreeLibraryAndExitThread(hinstdll, 0);
		return TRUE;
	default:
		return TRUE;
	}
}