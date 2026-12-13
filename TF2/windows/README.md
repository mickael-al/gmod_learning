# Menu autonome Windows x64

Cette cible construit `build/windows-x64/tf2-menu.dll`, une bibliothèque Windows x64 qui affiche un aperçu autonome du menu avec Nuklear et Win32 GDI.

Ouvre **MSYS2 UCRT64**. Depuis le dossier `TF2`, lance les commandes suivantes.

```bash
pacman -S --needed make mingw-w64-ucrt-x86_64-gcc
make -f Makefile.windows
```

La DLL expose `tf2_menu_show` dans `menu_api.h`. L’appel ouvre une fenêtre dans l’application hôte et revient à sa fermeture. La bibliothèque d’import `libtf2-menu.dll.a` permet de la lier à un programme Windows x64.

Pour tester la DLL, construis et lance son programme hôte.

```bash
make -f Makefile.windows demo
./build/windows-x64/tf2-menu.exe
```

Le code du menu se trouve dans `windows/menu.c`. Le programme hôte utilise `windows/main.c`. La DLL utilise les bibliothèques système GDI32, User32 et Msimg32.

Le backend `nuklear_gdi.h` provient du projet [Nuklear](https://github.com/Immediate-Mode-UI/Nuklear/blob/9c3dbb16474253ed98bafe3b0d74ea4d07ae610d/demo/gdi/nuklear_gdi.h). Cette révision utilise les événements reconnus par le `nuklear.h` du dépôt. Sa licence est incluse en tête de fichier.
