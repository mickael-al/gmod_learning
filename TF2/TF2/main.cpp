#include "main.h"

DWORD WINAPI init(LPVOID lpparam)
{
	MessageBoxW(nullptr, L"Je suis entré dans init()", L"Debug TF2", MB_OK);
	if (s::ready_to_blast()) {
		MessageBoxW(nullptr, L"Client", L"Debug TF2", MB_OK);
		s::setup_interfaces();
		s::setup_hooks();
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