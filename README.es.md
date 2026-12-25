# Imperivm Liga Steam

**Imperivm Liga Steam** es una versión modificada de [Imperivm Resurrected](https://github.com/imperivm-resurrected/imperivm-resurrected), el mod original creado por **THIONG**. Liga Steam incorpora mejoras propias para el multijugador en Steam.

Con el mod puedes jugar a **Imperivm HD · Great Battles of Rome** en salas de Steam, invitar a amigos, seguir partidas como espectador y competir en Liga y en guerras de clanes.

## Instalar y actualizar

1. Cierra el juego. Abre el instalador completo y selecciona la carpeta de Steam que contiene `gbr.exe`.
2. Inicia el juego desde Steam. A partir de la 1.0.9 verás un aviso en el menú principal cuando haya una nueva versión. Elige **Actualizar** o **Ahora no**. En versiones anteriores pulsa **Opciones → Sistema → Actualizaciones → Buscar ahora**.
3. Para jugar en la misma sala, incluido el modo espectador, todos debéis tener la misma compilación. Dos DLL de prueba pueden llevar el mismo número de versión y ser distintas. Si la sala rechaza la conexión, instala el mismo paquete que el anfitrión.

La carpeta `imperivm-liga-steam` contiene los fondos, las fuentes y los historiales. Al actualizar, el mod recupera los datos anteriores que falten. Conserva la carpeta de la instalación anterior para poder volver atrás. El archivo `imperivm-mod.ini` mantiene tus preferencias.

Consulta [cómo actualizar la DLL manualmente](README.md#actualizar-el-mod) si ya tienes los recursos instalados.

## Liga y Clanes

Activa Community Mod antes de buscar un rival. La Liga usa Conquista competitiva en 1 contra 1 y 2 contra 2. En **Multijugador → Clanes** puedes consultar el directorio y gestionar la plantilla. La [guía de Liga Steam](docs/steam-league.md) explica cómo se registran los resultados.

En **Multijugador → Liga**, **En la Liga** cuenta a quienes tienen abierta la sección o buscan partida, incluido tú. **Buscando** suma a los jugadores de las colas de 1v1 y 2v2. Usa el chat central para organizar una partida mientras esperas. Pulsa **Intro** para escribir y otra vez para enviar. El mensaje lo reciben los demás jugadores conectados al chat de la Liga.

## Controles

**Ctrl + rueda** ajusta el zoom. La rueda sola cambia de héroe. **Espacio** abre y cierra el mapa estratégico. **Alt** oculta o muestra las rutas de comercio.

### Mapa estratégico

En **Opciones → Interfaz → Mapa**, desactiva **Mapa estratégico animado** para abrir el mapa clásico del juego. El mapa animado está activo de inicio. La elección se guarda en cada ordenador y se aplica la próxima vez que abras el mapa. Los jugadores de una misma partida pueden usar mapas distintos.

En el mapa animado, el recuadro blanco señala el centro de la vista que recuperarás con Espacio. Un clic sobre el terreno o un doble clic en un edificio te lleva allí con el zoom anterior. Con los contornos activos, las tropas visibles llevan el tinte y el borde de su jugador. La rueda y los atajos de grupo centran la cámara al instante cuando el juego pide un desplazamiento.

### Legionario romano HD

Si está instalado el archivo opcional `imperivm-liga-steam/RHastatus-x4.irhd`, usa **Ctrl + rueda** para acercarte por encima de 1×. El legionario romano y su sombra usan las imágenes de mayor resolución con la paleta del juego. A 1×, al alejarte y en el mapa estratégico se usa el dibujo original. Para comparar a igual zoom, cierra el juego, cambia la extensión del archivo a `.off` y vuelve a entrar. Restaura la extensión para reactivar el detalle.

### Chat de Salas, Liga y partida

Usa **Multijugador → Salas** para preguntar quién crea partida o avisar de que tu sala está abierta. El chat del buscador es público. Cuando entras en una sala, el chat de esa partida se dirige solo a sus participantes. El chat público de la Liga tiene su propia conversación.

Con el chat abierto, haz clic derecho en un mensaje para copiar su texto. En el campo de escritura, **Ctrl+C** copia la selección o el borrador completo si no hay selección. Puedes seleccionar texto arrastrando el ratón o con **Ctrl+A**. **Ctrl+X** corta la selección y **Ctrl+V** pega en una sola línea. Pulsa **Intro** para enviar el mensaje.

### Turnos coordinados

Si una orden llega tarde, pasa al siguiente turno disponible y los demás pueden seguir jugando.
Imperivm elige a un jugador para coordinar los turnos. El creador conserva el control de la sala.

Los **turnos coordinados** vienen activados en cada sala normal nueva de Steam. El anfitrión puede desactivarlos en **Partida → Turnos coordinados** antes de pulsar **Listo**.
Se necesitan dos o más jugadores humanos. **Partida → Pausa por desconexión** empieza desactivada en cada sala. Con los turnos coordinados activos, el anfitrión puede habilitarla antes de pulsar **Listo**. Si se deja apagada, la partida sigue en cuanto Steam confirma quién queda. Si un bando se queda sin jugadores en pie, gana el otro. La pausa manual sigue disponible.

En **1 contra 1, 2 contra 2, 3 contra 3 y 4 contra 4** entre personas, confirmar **Salir** equivale a abandonar. Cuando los demás reciben el aviso y Steam confirma la salida, el jugador pierde su plaza y nadie espera por él. Una rendición tampoco inicia una espera. Si el juego se cierra sin aviso de abandono, se considera una desconexión.

Con la opción activada, el rival espera hasta **2 minutos** en un duelo. En equipos, cada persona dispone de una pausa de hasta **2 minutos** por partida. Las esperas simultáneas corren en paralelo. Si un equipo se queda sin jugadores en pie y sin nadie con tiempo para volver, gana el otro. Una persona desconectada puede solicitar volver a su equipo con la misma cuenta de Steam mientras la partida y su ejército sigan en juego, aunque no tenga pausa. La expulsión por acumular 128 turnos de retraso en equipos impide volver.

Las salas normales de Steam se crean con **espectadores activados**. El anfitrión puede cambiar el retardo o desactivarlos para esa sala. Las clasificatorias de Steam en curso se pueden seguir desde la lista de partidas con dos minutos de retardo.

Funciona en salas públicas, con contraseña y Solo amigos. Usad la misma compilación en todos los equipos.
La Liga y los torneos conservan su propio sistema de reconexión. Consulta [los detalles de la V1.4R](docs/coordinated-turns.md).

## Si algo falla

En **Opciones → Sistema → Si algo falla → Informe del problema**, pulsa **Crear**. Si el juego se ha cerrado, vuelve a abrirlo y crea el informe antes de iniciar otra partida.

Abre `00-summary.txt` dentro del ZIP. Ahí verás las incidencias detectadas por sesión, el turno y la línea del registro donde buscar. Si varios jugadores tuvieron el mismo problema, cada uno puede crear su informe. Comprobad que coincidan el identificador de partida y el turno original.

Los cinco últimos ZIP se guardan en `Logs\imperivm\reports` dentro de la carpeta del juego. Si la compresión falla, se abre la carpeta con los archivos. El mod no envía los informes. Revisa el contenido antes de compartirlo en una [incidencia](https://github.com/JoiKKo/imperivm-liga-steam/issues).

## Desarrollo y créditos

Las modificaciones de Liga Steam comenzaron el 21 de diciembre de 2026. A partir de la versión 1.2.9, entra en **Créditos → Código fuente** para abrir el código de tu versión en GitHub. En **Créditos → Licencias** puedes leer la GPLv3, la excepción para Steamworks y los avisos de terceros sin conexión. Elige el documento a la izquierda y usa la rueda o las flechas para desplazarte.

Consulta las [instrucciones de compilación](README.md#compilar), las [guías para crear contenido](sdk/README.md) y los [créditos](CREDITS.md).

## Licencia

- **Código** (`src/`, `tests/`, `tools/`): GPL-3.0-or-later con una excepción para Steamworks. Ver [LICENSE](LICENSE) y
  [ADDITIONAL-PERMISSION.md](ADDITIONAL-PERMISSION.md). Software de terceros: [THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md).
  Agradecimientos: [CREDITS.md](CREDITS.md).
- **SDK** (`sdk/`): MIT para el código y CC BY-SA 4.0 para las guías. Ver [sdk/LICENSE.md](sdk/LICENSE.md).
- **Imágenes** (`assets/`): todos los derechos reservados. Ver [assets/LICENSE.md](assets/LICENSE.md).

---

Imperivm Liga Steam es un proyecto de aficionados. No está afiliado a FX Interactive ni a Haemimont Games, ni cuenta con su apoyo.
Imperivm y Great Battles of Rome son marcas de sus respectivos propietarios.
