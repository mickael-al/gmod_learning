# Compteur Mann vs. Machine en C++

La rubrique Mann vs. Machine dans le menu existant de `TF2.sln` reçoit ses données de la cible `Server (TF)` du Source SDK officiel. Les deux composants fonctionnent dans la même instance du mod, qui héberge la partie MvM locale. Le serveur publie un relevé toutes les 250 ms.

Depuis la racine de `gmod_learning`, prépare un checkout de `ValveSoftware/source-sdk-2013` avec Visual Studio 2022 et Source SDK 2013 Multiplayer installé dans Steam. Les ancres du patch sont vérifiées sur le commit Valve `80092f45d567dd680e798f1f9245e719f5fe2155`. [Compilation du SDK Valve](https://github.com/ValveSoftware/source-sdk-2013#build-instructions)

```powershell
$sdk = 'C:\Dev\source-sdk-2013'
$example = (Resolve-Path '.\TF2\examples\source_sdk').Path
$serverPath = Join-Path $sdk 'src\game\server\tf'
git -C $sdk apply "$example\source-sdk-2013.patch"
if ($LASTEXITCODE -ne 0) { throw 'Application du patch au SDK impossible.' }
Copy-Item "$example\mvm_wave_status_server.cpp" $serverPath
Copy-Item '.\TF2\TF2\menu\mvm_wave_status.h' $serverPath
```

Dans le SDK, lance `src\createallprojects.bat`, ouvre `src\everything.sln` et compile `Client (TF)` et `Server (TF)` en x64. Démarre `Client (TF)` avec la configuration de lancement du mod Valve. Recompile aussi `TF2\TF2.sln` pour obtenir la version du menu qui affiche ce relevé.

Dans le mod, héberge `mvm_mannhattan` et sélectionne Empire Escalation. Quand ton menu est ouvert dans cette instance, il affiche les robots BLU vivants, les tanks vivants et les ennemis principaux encore à apparaître par type. Les robots de soutien et de mission déjà vivants restent inclus dans le premier compteur. La liste provient des compteurs de vague et l'ordre réel des apparitions dépend du planificateur du jeu.
