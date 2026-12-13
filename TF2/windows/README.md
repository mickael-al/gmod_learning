# Menu autonome Windows x64

Cette cible construit un exécutable C Windows avec le Nuklear du dépôt et un backend Win32 GDI. La fenêtre affiche un aperçu autonome du menu.

Ouvre **MSYS2 UCRT64**. Depuis le dossier `TF2`, lance les commandes suivantes.

```bash
pacman -S --needed make mingw-w64-ucrt-x86_64-gcc
make -f Makefile.windows
./build/windows-x64/tf2-menu.exe
```

`Makefile.windows` compile `windows/main.c`. Le point d’entrée et les sources de la cible Linux sont dans `src/`. L’exécutable utilise les bibliothèques système GDI32, User32 et Msimg32.

Le backend `nuklear_gdi.h` provient du projet [Nuklear](https://github.com/Immediate-Mode-UI/Nuklear/blob/9c3dbb16474253ed98bafe3b0d74ea4d07ae610d/demo/gdi/nuklear_gdi.h). Cette révision utilise les événements reconnus par le `nuklear.h` du dépôt. Sa licence est incluse en tête de fichier.
