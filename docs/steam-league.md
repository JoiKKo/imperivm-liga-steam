# Liga Steam

La Liga usa Steam para las salas, el chat y la clasificación. Los ordenadores de los participantes simulan la partida. La red de Steam puede elegir una ruta directa o retransmitida.

## Actividad y chat

En **Multijugador → Liga** se muestra la actividad de quienes usan una versión compatible con el chat. **En la Liga** incluye a cada persona una sola vez mientras tenga abierta la sección o busque partida. **Buscando** suma los jugadores de 1v1 y 2v2. Los contadores incluyen tu propia búsqueda y cuentan personas, incluso en 2v2. El emparejamiento sigue comprobando la compilación, el contenido y el nivel de los jugadores.

Cuando cancelas una búsqueda y mantienes abierta la Liga, sigues contando como conectado. Al encontrar partida sales del canal y de la cola. Si sales de la sección mientras buscas, sigues en la cola y puedes volver para leer el chat. Steam puede tardar unos segundos en reflejar un cambio. Un guion indica que el recuento todavía no está disponible.

El chat de Liga Steam es común para las dos modalidades. En **Multijugador → Salas** hay otro chat para organizar partidas antes de entrar. Pulsa **Intro** para escribir y vuelve a pulsarlo para enviar. Puedes copiar un mensaje con clic derecho y pegarlo con **Ctrl+V**. Los dos canales son públicos. Los demás participantes ven tu nombre de Steam y tu mensaje. No compartas contraseñas ni datos privados.

Salas y Liga Steam comparten una conexión. Mientras navegas por Multijugador en línea, incluso en Clanes o en la clasificación, sigues recibiendo mensajes de ambos canales. El filtro **Local** oculta el chat de Salas sin borrar el historial. Escuchar en segundo plano no te suma a los contadores de la otra sección. Si buscas partida, sigues contando en la Liga.

Cada chat guarda en memoria sus últimos 60 mensajes y recuerda por dónde ibas leyendo. Si ese mensaje ya ha salido del historial, vuelves al más antiguo disponible. Las pestañas indican cuántos mensajes de otras personas quedan sin leer, o muestran un punto si falta espacio. Pulsa el indicador para volver al chat. Si ya lo tienes abierto, el indicador y la flecha hacia abajo te llevan al final y marcan el chat como leído.

El historial dura lo que dura la sesión del canal. Se borra al salir de Multijugador sin una búsqueda activa, al entrar en una partida o al desconectarte de Steam. Steam no descarga mensajes anteriores a tu conexión. El chat privado de cada sala sigue siendo independiente.

## Guardado de partidas

El mod guarda una única copia automática cuando el motor ha terminado de simular la partida. En línea la guarda el anfitrión, en la carpeta `Online` de su perfil. Para verla, activa **Mostrar autoguardados** en la lista de partidas guardadas.

Ya no se crean copias por tiempo ni al salir antes del final, tampoco al jugar en solitario. Si quieres retomar una partida más tarde, guárdala a mano antes de salir. La reconexión conserva su propia copia de sincronización, que se crea con la partida detenida.

## Clanes en Steam

En **Multijugador → Clanes**, elige una etiqueta o acepta una invitación. El líder invita por SteamID64 y asigna cada cuenta a la plantilla principal o a la academia. Puede cambiar su puesto, retirar una invitación o expulsar al jugador. La plantilla admite al líder y otras 16 plazas, incluidas las invitaciones pendientes. Para ver cambios de otros jugadores pulsa **Actualizar**. Tras una expulsión o una salida hace falta una nueva invitación.

En **Clasificación**, busca el tag y selecciona un clan para ver su escudo, puesto, puntos, victorias, derrotas y plantilla. Cualquier jugador puede consultar los miembros confirmados, aunque no pertenezca a un clan. La cantera cuenta dentro del total. Pulsa sobre un jugador para abrir su perfil de Steam. Si todavía no hay avatar disponible, verás una silueta. También puedes abrir la ficha desde **Invitaciones** antes de pulsar **Aceptar**.

El líder puede elegir entre ocho símbolos y ocho colores. Pulsa **Crear clan** o **Guardar** para compartir el escudo. Los clanes ya registrados tienen un diseño automático que se mantiene al cambiar de tag. El diseño elegido se guarda en la misma entrada de Steam sin subir archivos de imagen.

La tabla de Steam `LS_Clans_v1` guarda una entrada por cuenta. Las etiquetas, escudos, identificadores, invitaciones, puestos y resultados pueden consultarse desde otros equipos, incluso si el líder está desconectado. Los datos del prototipo local se conservan aparte. Cada líder crea su clan en Steam y vuelve a invitar a sus jugadores. El mod no publica los ficheros de la prueba anterior.

En **Crear partida → WAR CLANS**, el líder elige entrenamiento o un clan rival. La academia es opcional. Se comprueba la plantilla al abrir la sala y se guarda quién participa al empezar. Las partidas puntuables requieren que los dos líderes jueguen en bandos opuestos, con el mismo número de jugadores por clan, de 1 a 4, sin IA ni espectadores. Entrenar con el propio clan no da puntos.

La clasificación se calcula en el mod. Se empieza con 1000 puntos y el ganador recibe 20 que pierde el rival. Los resultados recientes solo puntúan cuando coinciden los informes de ambos líderes. Si falta uno, el mod reintenta el envío. El cálculo depende de los clientes, sin árbitro independiente. Las desconexiones sin resultado y las partidas con desincronización no puntúan. La clasificación individual de Liga sigue separada.

La ficha pública muestra hasta cuatro resultados recientes por clan y conserva los totales confirmados anteriores. Cada participante guarda su historial detallado, capturas y repeticiones disponibles en `imperivm-liga-steam\Clans\<SteamID64>\` dentro del juego. Los archivos multimedia permanecen en ese PC.

En la edición de Steam de esta prueba, el directorio está activo por defecto. Para volver al prototipo local se puede establecer `Clans=0` en `[SteamLeague]` del archivo `imperivm-mod.ini` con el juego cerrado. Si falla la lectura online se muestra un error. No se sustituye el directorio remoto por la plantilla local. El mod limita las escrituras de Clanes para dejar margen a la Liga. Si Steam rechaza un cambio, pulsa **Actualizar** y comprueba su estado antes de repetirlo.

## Clasificaciones de la primera temporada

El mod creó las dos clasificaciones en Steam para Imperivm (AppID 752580). La autorización expresa del titular está pendiente de confirmación. En una segunda sesión se pudieron abrir y leer ambas con la creación desactivada.

| Modalidad | Nombre interno | Orden | Formato |
| --- | --- | --- | --- |
| 1 contra 1 | `IR_S1_1v1` | Descendente | Numérico |
| 2 contra 2 | `IR_S1_2v2` | Descendente | Numérico |

Deja `CreateBoards=0` en la sección `[SteamLeague]` de `imperivm-mod.ini`. Si falta esa opción, el mod también deja desactivada la creación. El jugador solo necesita consultar las tablas y enviar sus resultados.

En 1 contra 1 se empieza con 1000 de Gloria y cada partida cambia el saldo en un máximo de 32 puntos. La Liga descarta las puntuaciones que superan lo posible según las victorias y derrotas. Por ejemplo, con una victoria y ninguna derrota, el máximo es 1032. La clasificación completa, la portada y «Mi puesto» usan el mismo orden. Los amigos conservan su puesto global.

La versión 1.2.5 conserva los resultados válidos que ya figuraban en las tablas de la temporada I al preparar la actualización. Se comprueba que coincidan la modalidad, la cuenta, la Gloria y los datos de la partida. El nombre y el puesto pueden cambiar. Si se altera la puntuación de una partida anterior, la Liga descarta esa entrada.

Para las partidas nuevas, el mod lee la tabla completa y comprueba que al menos un rival haya registrado el mismo identificador de partida, los mismos participantes y un resultado compatible. En 2 contra 2 se comprueba la composición de los dos equipos. Un jugador que abandone puede perder aunque su compañero gane.

Cuando Steam acepta tu envío, puedes pulsar **Buscar otra partida** aunque aún falte la confirmación del rival. Si la Liga puede comprobar el resultado anterior y su puntuación, conserva en la tabla tus victorias, derrotas y Gloria confirmadas. Tu puesto puede cambiar si otros jugadores suben o bajan. El resultado más reciente sigue pendiente en tu historial. Sin un resultado anterior verificable, el puesto queda pendiente.

La Liga vuelve a comprobar los informes al actualizar la tabla y antes de enviar el siguiente resultado desde una clasificación recuperada. Si el rival confirma a tiempo, se incorpora la partida anterior una sola vez. Si sigue pendiente, la nueva partida usa los totales confirmados. Si todavía queda un envío local, debes esperar a que Steam lo acepte para buscar en esa modalidad. Las puntuaciones imposibles y las exclusiones de 1 contra 1 siguen fuera de la clasificación.

El filtro se aplica en el mod. Consultar la tabla conserva los datos originales de Steam. Los informes nuevos con historial guardan el cambio de Gloria junto con la duración. Las versiones anteriores pueden mostrar esa duración como desconocida. Para los duelos antiguos que carecen del cambio de Gloria, la Liga contrasta los encuentros anteriores y solo recupera la puntuación si el cálculo Elo da un valor único. Este cruce sigue dependiendo de los informes de los jugadores.

Queda por verificar el envío de puntuaciones al terminar partidas reales con varias cuentas. Esta edición requiere que Steam acepte las escrituras desde el cliente. Si Steam rechaza la consulta o falta una tabla, la búsqueda de esa modalidad queda bloqueada. Si falla el envío del resultado, el mod lo guarda y lo reintenta. Los registros de `Logs/imperivm` permiten distinguir errores de Steam y tablas ausentes.

## Conquista competitiva en la Liga

Activa **Community Mod** en **Contenido** y reinicia el juego antes de buscar partida. La Liga comprueba que el mod está cargado y que incluye **Conquista competitiva**. La sala de Liga elige automáticamente este modo en 1 contra 1 y 2 contra 2. Las salas normales conservan su propio tipo de partida.

## Historial de cada jugador

En **Historial completo** puedes recorrer todas las partidas que conserva este PC, hasta 500 por cuenta y modalidad. Elige 1 contra 1 o 2 contra 2 y usa la rueda del ratón o la barra de desplazamiento. Las partidas más recientes aparecen arriba.

Para consultar las partidas de otro jugador, selecciona su fila en la clasificación y desplázate por la lista de su ficha. Cada encuentro conserva su propio identificador, incluso cuando vuelves a jugar contra el mismo rival. La ficha muestra los datos disponibles sobre el resultado, duración, mapa y civilizaciones. En 2 contra 2 también se muestra el compañero.

El mod combina los informes de los participantes con el historial confirmado de este equipo. Si hay menos informes que partidas jugadas, la ficha indica cuántas se han podido recuperar. Una raya indica que falta un dato. El balance permite deducir el resultado cuando todas las partidas fueron victorias o todas fueron derrotas.

Cada entrada de Steam admite el resumen completo de la última partida y registros abreviados de hasta 13 anteriores en 1 contra 1 o 5 en 2 contra 2. Cada PC conserva las partidas que va viendo en archivos separados por cuenta y modalidad en `imperivm-liga-steam\league-steam`. El archivo local sirve para consultar la ficha. Solo los informes descargados de Steam permiten obtener un puesto. Un equipo nuevo puede mostrar menos partidas si ya no quedan informes de ellas en Steam.

Las versiones anteriores pueden dejar de reconocer las filas con el resumen ampliado. Usad la misma DLL para jugar en Liga.

## Identidad de la Liga

El título y el águila de Liga Steam van integrados en la DLL. El menú conserva el fondo de laurel. Los perfiles, los ajustes, los fondos y el historial siguen en las rutas existentes para conservar las partidas y las preferencias al actualizar.

## Colores y resumen de partida

En las salas y los torneos, elige un color personalizado en el anillo exterior y ajusta el brillo en la parte activa de la barra. El centro de la rueda y el 35 % inferior de la barra quedan bloqueados. Si pulsas en una zona bloqueada, elige otro color para habilitar **Usar**. Esto no afecta a los colores predefinidos ni a la paleta personal de Opciones.

La paleta **Liga** te muestra en azul, a tus aliados en tonos verdes y a tus rivales en rojos y violetas. Se activa al usar los ajustes predeterminados y respeta las paletas personalizadas. Puedes cambiarla en Opciones.

En **Opciones → Partida → Formato de estadísticas** puedes elegir qué ver al ganar o perder. **Tabla clásica (IRResumen)** viene seleccionada por defecto. **Equipos y MVP** agrupa a los jugadores por equipo y muestra al héroe de mayor nivel registrado del MVP. En ambos resúmenes puedes pulsar F4 para ver el mapa y el marcador y Esc para volver. **Juego original** conserva la pantalla del juego. La elección se guarda en tu equipo.

Al terminar, la tabla muestra las civilizaciones y resalta en amarillo los máximos de cada columna excepto en muertes, donde destaca el mínimo. En la tabla clásica el retrato identifica la unidad más usada y el número muestra la puntuación MVP sobre 100, redondeada al entero más cercano. Pasa el ratón por encima para consultar las centésimas y, si está disponible, la cantidad de unidades de ese tipo. Pulsa el icono del gráfico para ver las estadísticas detalladas o la flecha para abrir el menú final.

En Conquista competitiva y Tempo competitivo, los dos resúmenes, el MVP, los gráficos y las nuevas partidas del perfil local consultan las bajas y muertes de Community Mod por jugador. Se usa la misma pareja de contadores que en IRResumen 63. Si ambas cifras son cero o la lectura falla, se conservan las del juego. Un cero en una sola columna sí cuenta. Cuando se desconoce el modo, se comprueban también esos contadores. Los informes que se envían a la liga mantienen los valores originales.

Los dos resúmenes del mod aplican la puntuación de IRResumen 63. Las capturas valen hasta 30 puntos, el daño infligido 20, las bajas causadas 10 y la salud de las unidades eliminadas 10. Cada valor se compara con el mayor de la partida. Conservar unidades aporta hasta 20 puntos y minimizar la salud perdida hasta 10. Estas dos comparaciones usan el mínimo de la partida y suman 10 unidades o 4000 puntos de salud a ambos valores antes de dividir. Si solo algunos jugadores han ganado, sus cuatro métricas ofensivas se multiplican por 1,25 y las dos de pérdidas se dividen por 1,25 antes de la comparación.

También se puede obtener el MVP tras una derrota, aunque la partida continúe. En un empate a centésimas se compara el daño ajustado y, si sigue el empate, se comparte el distintivo. Las capturas cuentan los cambios de dueño registrados durante la partida. Cuando faltan datos necesarios para comparar, por ejemplo tras cargar sin historial de capturas, aparece un guion. Esta puntuación solo afecta al resumen y no cambia la clasificación de Steam.

## Accesos directos en el mapa estratégico

Al abrir el mapa con **Espacio** se mantiene la barra de grupos de la vista normal. Haz clic en un icono para seleccionar su grupo y doble clic para volver al terreno centrado en él. La segunda columna, con los grupos 6 a 9 y 0, depende de la misma opción que en la vista normal.

Con el mapa abierto, gira la rueda para cambiar de héroe. El recuadro se desplaza al héroe elegido sin cerrar el mapa. Pulsa **Espacio** para bajar a esa posición con el zoom anterior. Si solo mueves el puntero, volverás al lugar desde el que abriste el mapa.

## Buscar actualizaciones

Al llegar por primera vez al menú principal en cada arranque, la 1.0.9 consulta el manifiesto firmado de GitHub en segundo plano. Si hay una versión posterior, muestra su número y las novedades. Elige **Actualizar** para instalar o **Ahora no** para aplazarlo. Si el juego está al día o no hay conexión, la comprobación de inicio no interrumpe el menú.

Pulsa **Opciones → Sistema → Actualizaciones → Buscar ahora** para comprobar la versión y ver las novedades de una actualización disponible, incluso si antes elegiste **Ahora no**.

## Recuperar los fondos

Tras aceptar la actualización y reiniciar, al llegar al menú se comprueban los 22 fondos. Si falta alguno, se descarga `liga-fondos.zip` desde la publicación de la versión instalada y se comprueba su SHA-256 con la huella incluida en la DLL del parche firmado. Solo se instalan los archivos ausentes. Para volver a comprobarlos, pulsa **Opciones → Sistema → Actualizaciones → Buscar ahora**. Reinicia cuando el juego indique que ha terminado.

## Tiempos de la Liga

Hay 30 segundos para aceptar. Tras la aceptación, el anfitrión dispone de hasta 90 segundos para crear la sala. Cuando la sala está registrada, los jugadores tienen 60 segundos para elegir y pulsar **Listo**. Si todos están listos, comienza la cuenta atrás de 5 segundos del juego. El margen para recibir las confirmaciones de Steam solo se aplica a decisiones tomadas a tiempo.

Durante la cuenta atrás, la Liga comprueba que las cuentas emparejadas estén en la sala de juego asignada y sigan listas. Si falta alguien, se interrumpe la cuenta atrás. Si se cancela el emparejamiento antes de empezar, nadie pierde puntos y se puede volver a buscar sin rendirse. Una caída tras el inicio sigue las reglas de reconexión de la partida.

## Turnos coordinados V1.4R en partidas normales

Los **turnos coordinados** vienen activados en cada sala normal nueva de Steam, ya sea pública, con contraseña o solo para amigos. El anfitrión puede desactivarlos en **Partida → Turnos coordinados** antes de pulsar **Listo**. Si cambia, los invitados deben confirmar de nuevo y el inicio espera a que todos reciban el ajuste. Se necesitan al menos dos jugadores humanos y la misma compilación. Al comenzar, buscad el aviso «Turnos coordinados activos». El creador conserva la sala y el juego elige quién organiza las órdenes cada 120 ms.

Las órdenes tardías pasan al siguiente turno disponible. Si un invitado se retrasa, su equipo intenta recuperar el ritmo sin saltarse turnos. Si sigue con 128 turnos pendientes de confirmar al publicar el siguiente, queda fuera. En las partidas con más de dos jugadores no puede volver a entrar. Un bloqueo del coordinador todavía puede afectar a todo el grupo.

La opción **Partida → Pausa por desconexión** empieza desactivada en cada sala. El anfitrión puede activarla antes de pulsar **Listo** si los turnos coordinados están habilitados. Todos ven el mismo ajuste, que se mantiene al cambiar de anfitrión y al volver a cargar la partida. La pausa manual funciona igual que antes.

En duelos y equipos equilibrados de dos a cuatro personas por bando, confirmar **Salir** comunica un abandono definitivo. Cuando llega el aviso y Steam confirma la salida, el jugador pierde su plaza sin iniciar una espera. Cancelar el diálogo conserva la plaza. Si el proceso termina o se pierde la conexión sin que llegue la confirmación, se trata como desconexión.

**Con la opción desactivada**, al confirmarse una desconexión en un duelo gana el rival. En equipos, la partida sigue tras el cambio de conexiones si ambos equipos tienen jugadores activos. Si uno se queda sin ellos, gana el otro. El jugador desconectado puede pedir volver a su equipo mientras su ejército y la partida sigan activos.

**Con la opción activada**, en un **1 contra 1 entre dos personas**, la partida se detiene cuando Steam confirma la desconexión. El rival ve una cuenta atrás de **2 minutos** de tiempo real. Esto también se aplica si se cierra el juego del anfitrión o la partida estaba en pausa.

Vuelve a abrir el juego con la misma cuenta de Steam y acepta volver a la partida. Debes entrar en la sala antes de que el contador llegue a cero. Si lo consigues, ambos cargaréis el mismo guardado y recuperarás tu ejército. La carga puede terminar después del plazo. Si se cancela antes de confirmar la carga, puedes volver a intentarlo con el tiempo que quede.

La rendición confirmada en un duelo da la victoria al rival sin esperar. Si vence el plazo sin que hayas vuelto, gana quien se quedó.

Con la pausa activada en **2 contra 2, 3 contra 3 y 4 contra 4** con dos equipos formados solo por personas, la primera desconexión de cada jugador que sigue en juego pausa la partida hasta **2 minutos**. Cada nombre aparece con su propio contador. Si otra persona se desconecta, su plazo empieza al confirmarse su salida y los dos contadores siguen corriendo. Cambiar de anfitrión o recargar para que alguien vuelva conserva las pausas usadas y el tiempo pendiente.

Si quedan jugadores activos en ambos equipos, la partida sigue en cuanto se resuelven las esperas. Si un equipo se queda sin jugadores activos y sin nadie que pueda regresar dentro del plazo, gana el rival. Un jugador derrotado o rendido no genera una pausa. Quien ya gastó su pausa puede pedir volver mientras siga en juego y la partida continúe. La recarga compartida sigue siendo necesaria para recuperar el ejército.

En los demás formatos con turnos coordinados se conserva la victoria del último jugador activo cuando Steam confirma que está solo. Un resultado ya decidido nunca se sustituye.

Las **salas normales de Steam** se crean con espectadores habilitados y 30 segundos de retardo o el último retardo elegido. El anfitrión puede desactivarlos para esa sala. Las contraseñas y el acceso solo para amigos se mantienen. En la lista de partidas también aparecen las retransmisiones de clasificatorias de Steam ya iniciadas, con 120 segundos de retardo. Las copas respetan la configuración del organizador. WAR CLANS y LAN mantienen sus restricciones.

Si se cancelan los turnos, el ZIP del informe incluye `rejoin/turns.txt`. Comprobad la fecha de inicio de la partida. El archivo guarda la última cancelación, el motivo, el turno y el asiento que la detectó (`Origin`). El jugador que retransmite el aviso (`Sender`) puede ser otro. Los asientos se numeran desde cero.

### Comparar informes de varios jugadores

En **Opciones → Sistema → Si algo falla**, cada jugador puede crear un informe. El archivo `00-summary.txt` ordena las incidencias de cada sesión de más reciente a más antigua. Los números de jugador empiezan en 1 y corresponden a los puestos técnicos desde 0. El primer jugador que detectó una diferencia no es necesariamente quien la provocó. Una excepción registrada puede haberse recuperado. El archivo `report-info.txt` indica la fecha local de cada registro de origen. Los archivos adjuntos pueden proceder de partidas diferentes.

En Windows, desde el directorio del código fuente, ejecuta en PowerShell

```powershell
.\tools\compare-reports.ps1 -Path .\jugador1.zip,.\jugador2.zip
```

La herramienta lee `diagnosis.json` o, en versiones anteriores, `rejoin/turns.txt`. Compara el identificador de partida y el turno original. Revisa las diferencias de compilación, recarga, origen y motivo antes de vincular los avisos. Dos equipos pueden detenerse en turnos locales distintos. Una cancelación sin registro coincidente se indica por separado. Los registros de fallos incluyen la ruta y la línea dentro del ZIP. Para investigar una desincronización, revisa las primeras diferencias de estado y las capturas disponibles en `rejoin/desync.txt`.

En Liga, torneos, WAR CLANS, partidas guardadas, LAN y partidas que empiezan con un único humano se conserva el sistema de turnos anterior. Los cinco minutos para reconectar en Liga siguen vigentes. En el código fuente, consulta `docs/coordinated-turns.md` para ver cómo probarlo.

## Prueba local

Al iniciar el ejecutable directamente en desarrollo, Steam necesita saber qué aplicación está probando. La [guía de inicialización de Valve](https://partner.steamgames.com/doc/sdk/api) describe el archivo local `steam_appid.txt` junto a `gbr.exe`. Para esta prueba contiene únicamente `752580`. La carpeta de trabajo ha de ser la del juego. Se necesita Steam abierto con una cuenta que tenga licencia. El archivo de desarrollo queda fuera del ZIP de distribución.

## Prueba con varias cuentas

- Instalar exactamente la misma DLL y el mismo contenido en dos equipos. Para 2 contra 2 se requieren cuatro equipos y cuentas distintas.
- Comprobar el nombre de Steam, la tabla global y la de amigos en cada modalidad. Una cuenta nueva comienza con 1.000 puntos y aparece en la tabla tras puntuar.
- Iniciar una búsqueda simultánea. Rechazar una propuesta y dejar que caduque otra. Ninguna debe cambiar la Gloria.
- Volver a buscar, aceptar todos, elegir civilización y color, pulsar Listo y comprobar que el mapa y los equipos coinciden. Al terminar, comparar los resultados y volver a abrir el juego.
- Probar una reconexión antes de cinco minutos y terminar la partida. En otra, dejar vencer el plazo con el juego cerrado. Volver a abrir la misma copia con la misma cuenta y comprobar que la derrota se registra una sola vez, incluso tras otro reinicio.
- Abrir el mapa con Espacio, mover el ratón al lado contrario y volver con Espacio. Comprobar que se conserva la posición y el zoom. Repetir con un solo clic izquierdo sobre terreno vacío para bajar al punto elegido.
- Desde la vista cenital, seleccionar un foro, un fortín, una aldea, una puerta, una muralla. Comprobar que la vista sigue abierta y la selección se actualiza al cambiar de objetivo. Hacer doble clic en el mismo objetivo para bajar al terreno. Un clic sobre una tropa baja al terreno sin seleccionarla. Probar también una orden pendiente con destino en suelo vacío.
- Comprobar a 1600 × 900 y 2560 × 1440 que el terreno llega a ambos lados, que se ven las cuatro esquinas y que los contornos, los tiempos y las conexiones de suministro coinciden con los edificios.
- Probar Ctrl + rueda, la rueda sola para los héroes y una cadena de órdenes con Mayús. Revisar que se marcan los destinos sin unirlos con una línea amarilla y que el aviso de hambre sigue a la unidad afectada.

## Reglas y límites

Las [salas de Steam](https://partner.steamgames.com/doc/features/multiplayer/matchmaking) separan las colas por modalidad, compilación y contenido. Al principio se buscan rivales a 200 puntos o menos. El margen se amplía cada 20 segundos y se abre por completo a los dos minutos. En 2 contra 2 el jugador de mayor puntuación se empareja con el de menor puntuación.

El cálculo usa Elo con factor 32, media de equipo y mínimo de cero puntos. Se descartan desincronizaciones e informes incompatibles con la sala, los participantes o el contenido. El juego conserva hasta 500 partidas por modalidad y equipo, separadas por cuenta. La clasificación global de Steam es independiente de ese historial.

Una desconexión da cinco minutos para volver a la partida. Reiniciar el juego no amplía el plazo. Si vence mientras el juego está cerrado, el mod procesa la derrota al volver a abrir la misma copia con la misma cuenta. Si el juego se cierra de golpe, el plazo se calcula desde el último guardado de la partida en curso, que se actualiza aproximadamente cada 30 segundos. Un informe incompleto o una partida guardada con la versión anterior no generan por sí solos una derrota automática.

Los envíos pendientes bloquean nuevas búsquedas de esa modalidad hasta que se resuelvan. Si el jugador nunca vuelve a abrir esa copia, ningún servidor independiente puede enviar la derrota en su nombre.

La [actualización de puntuaciones](https://partner.steamgames.com/doc/api/ISteamUserStats#UploadLeaderboardScore) utiliza el valor absoluto para admitir tanto victorias como derrotas. Cada envío vuelve a leer los resultados de esa cuenta y comprueba el identificador de partida antes y después de escribir. Esto evita duplicados accidentales. No garantiza que los participantes envíen resultados veraces ni que ambas cuentas se actualicen a la vez.

Las pruebas automatizadas simulan Steam. Esta versión no migra cuentas o puntos previos, ni incluye torneos, invitaciones de dúo, sanciones centralizadas o un servicio de arbitraje.
