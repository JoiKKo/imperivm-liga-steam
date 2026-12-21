# Imperivm · Liga Steam

Canal de actualizaciones de la edición Liga Steam de [Imperivm Resurrected](https://github.com/THIONG/imperivm-resurrected). Esta copia conserva la licencia y los créditos del proyecto original. Requiere el juego de Steam y una instalación previa del mod con sus recursos.

## Actualizar el mod

1. Abre [la última versión](https://github.com/JoiKKo/imperivm-liga-steam/releases/latest) y descarga el ZIP cuyo nombre empieza por `imperivm-liga-steam-`. Los dos archivos «Source code» contienen el código para desarrolladores.
2. Cierra el juego. En Steam, abre las propiedades del juego y busca la carpeta de archivos instalados. Guarda la `winmm.dll` de esa carpeta en otro lugar.
3. Extrae la nueva `winmm.dll` al lado de `gbr.exe`. Conserva `steam_api.dll`, los fondos, las partidas y tus ajustes. Si surge un problema, cierra el juego y recupera la copia de seguridad.
4. Abre el juego y comprueba la versión de Liga Steam en el menú. Para jugar en Liga, todos debéis usar la misma DLL.

Desde la versión 1.0.0, **Opciones → Sistema → Actualizaciones → Buscar ahora** consulta este canal solo cuando lo pides. Mientras sea privado, pulsa **Abrir GitHub** y usa una cuenta con acceso al repositorio. Un error 403 o 404 también puede indicar que la publicación aún no está disponible. Quien tenga acceso al repositorio podrá ver también el código.

Si el canal se hace público en el futuro, el juego podrá verificar los parches desde el menú antes de ofrecer su instalación. Comprueba la firma del manifiesto, la versión, la dirección, las notas, el tamaño y el SHA-256 del archivo. La copia manual de una DLL descargada desde el navegador o recibida por Discord queda fuera de esta comprobación.

## Compilar

Usa una consola de desarrollo x86 de Visual Studio con C++17, CMake, Ninja, Node.js y el SDK de Steamworks instalado por separado. Define `STEAMWORKS_SDK` con la carpeta que contiene `public\steam\steam_api.h`. El directorio `sdk/` de este proyecto contiene las guías y ejemplos para crear mods.

```bat
call tools\run-tests.bat
cmake -S . -B build\liga -G Ninja -DCMAKE_BUILD_TYPE=Release -DIMPERIVM_BUILD_DLL=ON -DIMPERIVM_BUILD_TESTS=OFF -DIMPERIVM_STEAM_LEAGUE=ON -DIMPERIVM_COORDINATED_TURNS=ON "-DSTEAMWORKS_SDK=%STEAMWORKS_SDK%"
cmake --build build\liga
```

## Publicar una actualización de Liga Steam

El número de esta edición se mantiene en `kReleaseTag`, en [steamupdate.h](src/mods/steamupdate.h). Antes de compilar, incrementa los tres componentes de versión según corresponda y redacta `release-notes/X.Y.Z.md` en los tres idiomas. Conserva la versión base del proyecto original.

Ejecuta estos comandos en PowerShell desde la raíz del proyecto, en el perfil de Windows que dispone de la clave de firma. La carpeta de salida debe ser nueva.

```powershell
$version = '1.0.0'
$notes = Get-Content -LiteralPath "release-notes/$version.md" -Encoding UTF8 -Raw
.\tools\steam-update.ps1 -Dll .\build\liga\winmm.dll -Out ".\release\$version" -Notes $notes
```

Publica el código correspondiente en esta cuenta y crea una versión estable de GitHub con la etiqueta `vX.Y.Z`. Usa las notas como descripción y adjunta los dos archivos generados, `version.json` e `imperivm-liga-steam-X.Y.Z.zip`. Comprueba que sea la última versión estable y que conserve la visibilidad prevista. El parche actual distribuye únicamente la DLL.

La firma se realiza mediante una clave no exportable de Windows. Si pierdes ese perfil o el equipo, habrá que distribuir de forma manual una compilación que reconozca otra clave. Esta firma identifica los parches ante el mod. Windows utiliza un sistema distinto para la firma de ejecutables.

[Guía de Liga Steam](docs/steam-league.md) · [Licencia](LICENSE) · [Permiso adicional para Steamworks](ADDITIONAL-PERMISSION.md) · [Créditos](CREDITS.md) · [Dependencias](THIRD-PARTY-NOTICES.md)
