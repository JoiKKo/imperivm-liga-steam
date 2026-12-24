# Imperivm Liga Steam

**Imperivm Liga Steam** es una versión modificada de [Imperivm Resurrected](https://github.com/imperivm-resurrected/imperivm-resurrected), el mod original creado por **THIONG**. Liga Steam incorpora mejoras propias para el multijugador en Steam.

Incluye Liga 1 contra 1 y 2 contra 2, clasificación, clanes y salas con espectadores. Requiere tener **Imperivm HD · Great Battles of Rome** instalado en Steam.

Consulta la [guía del jugador](README.es.md) para instalarlo, configurar el mapa y utilizar los controles.

El código de Liga Steam se modifica desde el 21 de diciembre de 2026 y se distribuye bajo la [GPLv3 o posterior](LICENSE) con una [excepción para Steamworks](ADDITIONAL-PERMISSION.md). Desde la 1.2.9, **Créditos → Licencias** permite leer los textos completos sin conexión. **Créditos → Código fuente** abre en GitHub la versión instalada.

En **Multijugador → Liga** puedes ver cuántas personas están conectadas y cuántas buscan partida en 1v1 o 2v2. El [chat de la Liga](docs/steam-league.md#actividad-y-chat) sigue visible mientras esperas rival.

En **Multijugador → Salas** puedes acordar quién crea una partida en el chat público antes de entrar en una sala. Este canal está separado del chat de la Liga y del chat de cada partida.

## Actualizar el mod

1. Abre [la última versión](https://github.com/JoiKKo/imperivm-liga-steam/releases/latest) y descarga el ZIP cuyo nombre empieza por `imperivm-liga-steam-`. Los dos archivos «Source code» contienen el código para desarrolladores.
2. Cierra el juego. En Steam, abre las propiedades del juego y busca la carpeta de archivos instalados. Guarda la `winmm.dll` de esa carpeta en otro lugar.
3. Extrae la nueva `winmm.dll` al lado de `gbr.exe`. Conserva `steam_api.dll`, los fondos, las partidas y tus ajustes. Si surge un problema, cierra el juego y recupera la copia de seguridad.
4. Abre el juego y comprueba la versión de Liga Steam en el menú. Para jugar en Liga, todos debéis usar la misma DLL.

Desde la 1.0.9, el mod comprueba la última versión al abrir el menú principal. Si hay una actualización, muestra tu versión, la disponible y sus novedades. Pulsa **Actualizar** para instalar o **Ahora no** para seguir jugando. Puedes volver a consultar el canal público desde **Opciones → Sistema → Actualizaciones → Buscar ahora**. Si faltan fondos después de instalar, deja que termine la descarga antes de reiniciar.

El actualizador verifica la firma del manifiesto, la versión, la dirección, las notas, el tamaño y el SHA-256 del archivo. La copia manual de una DLL descargada desde el navegador o recibida por Discord queda fuera de esta comprobación.

En **Multijugador → Clanes** puedes consultar el directorio de Steam y gestionar tu plantilla. Consulta en la [guía de Liga Steam](docs/steam-league.md) quién puede unirse a una sala WAR CLANS y dónde se guarda su historial.

## Compilar

Usa una consola de desarrollo x86 de Visual Studio con C++17, CMake, Ninja, Node.js y el SDK de Steamworks instalado por separado. Define `STEAMWORKS_SDK` con la carpeta que contiene `public\steam\steam_api.h`. El directorio `sdk/` de este proyecto contiene las guías y ejemplos para crear mods.

```bat
call tools\run-tests.bat
cmake -S . -B build\liga -G Ninja -DCMAKE_BUILD_TYPE=Release -DIMPERIVM_BUILD_DLL=ON -DIMPERIVM_BUILD_TESTS=OFF -DIMPERIVM_STEAM_LEAGUE=ON -DIMPERIVM_COORDINATED_TURNS=ON "-DSTEAMWORKS_SDK=%STEAMWORKS_SDK%"
cmake --build build\liga
```

## Publicar una actualización de Liga Steam

El juego, las salas, el actualizador y las propiedades de la DLL toman su versión de [version_info.h](src/core/version_info.h). Para publicar una nueva versión, actualiza allí las formas de texto y numérica y redacta `release-notes/X.Y.Z.md` en los tres idiomas.

Ejecuta estos comandos en PowerShell desde la raíz del proyecto, en el perfil de Windows que dispone de la clave de firma. La carpeta de salida debe ser nueva.

```powershell
$version = (Get-Item .\build\liga\winmm.dll).VersionInfo.ProductVersion
$notes = Get-Content -LiteralPath "release-notes/$version.md" -Encoding UTF8 -Raw
.\tools\steam-update.ps1 -Dll .\build\liga\winmm.dll -Out ".\release\$version" -Notes $notes
```

Publica el código correspondiente en esta cuenta y crea una versión estable de GitHub con la etiqueta `vX.Y.Z`. Usa las notas como descripción y adjunta los dos archivos generados, `version.json` e `imperivm-liga-steam-X.Y.Z.zip`. Comprueba que sea la última versión estable y que conserve la visibilidad prevista. Adjunta también el paquete de fondos verificado por esa versión. El parche actual distribuye únicamente la DLL.

La firma se realiza mediante una clave no exportable de Windows. Si pierdes ese perfil o el equipo, habrá que distribuir de forma manual una compilación que reconozca otra clave. Esta firma identifica los parches ante el mod. Windows utiliza un sistema distinto para la firma de ejecutables.

[Guía de Liga Steam](docs/steam-league.md) · [Licencia](LICENSE) · [Permiso adicional para Steamworks](ADDITIONAL-PERMISSION.md) · [Créditos](CREDITS.md) · [Dependencias](THIRD-PARTY-NOTICES.md)
