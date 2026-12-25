# Imperivm Warclans · diagnóstico voluntario

## Preferencia del jugador

En la compilación conectada, si falta la clave `[Telemetry] ConsentFor` de `imperivm-mod.ini`, el menú principal muestra **Mantener activo** como opción predeterminada. Se explica el destino y el plazo de conservación antes de iniciar el diagnóstico. **Desactivar** guarda la negativa. **Más tarde** o Esc omiten la sesión y dejan la elección para el siguiente inicio. El jugador puede cambiarla en **Opciones → Sistema → Diagnóstico opcional → Compartir informes técnicos** y pulsar Aplicar o Aceptar.

Un valor vacío procedente de una compilación anterior y el valor `off` conservan la opción desactivada. Un destino distinto, incluido `local-v1`, tampoco habilita el envío. El guardado de otros ajustes deja intacta la preferencia. Una elección nueva vacía la cola de ese destino y omite el indicador de cierre de la sesión anterior. Se avisa si Windows no permite guardar la elección.

La compilación de prueba solo local arranca con la opción desmarcada. En **Opciones → Sistema → Diagnóstico opcional → Prueba solo local**, Aceptar o Aplicar guarda el consentimiento para `local-v1`. Desactivar la opción borra la cola de ese destino. El botón Vaciar solicita el borrado sin desactivar las mediciones siguientes. Los ZIP manuales conservan su propio flujo.

La versión local carece de destino de red y de credenciales. El panel de demostración utiliza únicamente datos de prueba. Puede abrirse desde el disco y se identifica como simulación. El panel privado se genera aparte para el proyecto definitivo. No sirve el HTML de demostración para entrar en producción.

## Recogida y límites

- Los contadores se leen donde el mod ya conoce el resultado. La ruta de simulación no calcula nuevas huellas ni genera órdenes. Los intentos empiezan en la cuenta atrás o, si no existe, al iniciarse la sesión. En la compilación conectada un anfitrión participante añade a la cuenta atrás una etiqueta aleatoria de 128 bits creada con el generador del sistema operativo. Si no se puede compartir, los informes se cuentan por separado. Sin etiqueta común puede sobreestimarse el número de intentos.
- El resumen incluye versión y compilación, rol, modalidad, arranque, tiempos máximos de carga y silencio observado, ping de la cuenta atrás cuando está disponible, FPS mínimos observados, interrupciones, bloqueo, excepciones, rechazos de regreso por pausa, estado de confirmación de Liga y divergencias de repetición. Un cero en las duraciones puede indicar ausencia de muestras. El ping no representa el promedio de la sesión.
- Solo al detectar divergencia se copian hasta 64 muestras existentes del estado local. Las posiciones, el texto de órdenes, los temporizadores individuales y los mensajes quedan fuera. Las muestras contienen el turno, ocho contadores de sincronización, duración de turno, máscara de puestos, velocidad y reloj. Se compara la misma generación de recarga y el mismo turno original. Una divergencia de reproducción se clasifica aparte. La imagen de cámara y el terreno explorado no se validan de forma independiente.
- Si el proceso termina antes de guardar el resumen, el inicio siguiente puede registrar un cierre inesperado mediante el marcador existente. Los detalles de una excepción fatal pueden perderse. El programa no intenta subir archivos desde el manejador del fallo.
- Los callbacks de observación usan memoria acotada y no esperan por el bloqueo. Se pueden perder muestras por contención. Hay ocho resúmenes pendientes en memoria. Al llenarse se descarta el más antiguo. Un trabajador se encarga de preparar, cifrar y enviar fuera de la partida. El almacenamiento usa DPAPI de Windows y hasta 64 archivos de 16 KiB en `liga-telemetry-<referencia>` junto al ejecutable, con `local-v1` para la prueba sin conexión. Los registros caducan a los siete días y se retiran al revisar la cola. No editar ni mover esos archivos entre destinos.
- La versión conectada necesita un consentimiento nuevo para la referencia de proyecto. El envío se realiza por HTTPS a la función fija, sin redirecciones ni cookies. Reutiliza el identificador de informe al reintentar. Se posponen los envíos durante la partida. Desactivar impide nuevos reintentos, aunque no revoca una solicitud ya transmitida.
- El esquema de entrada es cerrado. No se solicitan nombres, SteamID, equipo, rutas, IP en el cuerpo, texto libre, chat, logs, capturas ni repeticiones. La función utiliza un seudónimo rotatorio de origen para la cuota temporal. La infraestructura puede conservar metadatos de conexión. Revisar registros, copias de seguridad y aviso a los participantes antes de la beta.

## Comprobar sin conexión a Supabase

Ejecutar desde la raíz con Windows, Node 24, Chrome y MSVC x86. Las dependencias de prueba están fijadas en el archivo de bloqueo. La instalación inicial de dependencias puede requerir conexión al registro de npm. Los ensayos usan PostgreSQL embebido PGlite y peticiones en memoria. Chrome ejecuta el panel sin conexión. Se puede seleccionar otro ejecutable con `CHROME_BIN`.

```powershell
tools\run-tests.bat
npm ci --prefix supabase/tests --ignore-scripts --no-audit --no-fund
$native = & build\tests\isolated\telemetry\test_telemetry_worker.exe --fixture
if ($LASTEXITCODE) { throw 'Worker failed' }
$native | Where-Object { $_.StartsWith('{"schema":1') } | Set-Content -Encoding ascii build/native-test.json
node supabase/tests/local.mjs build/demo-test.json build/native-test.json
node supabase/tests/panel.mjs build/demo-test.json build/panel-local.html
```

Para comparar el orden de las pruebas, ejecutar `build/tests/test_turnsession.exe` y repetir con `--reverse`. Cada ejecución contrasta en memoria las secuencias de turnos y los paquetes de órdenes ya decodificados. Los tiempos se refieren a un proceso de pruebas, no al motor gráfico. `test_telemetry_worker` sustituye únicamente la salida HTTP por un receptor simulado y usa una carpeta de trabajo aislada. `test_telemetry` cubre el cifrado, la caducidad, la saturación y la retirada del consentimiento.

## Preparar un despliegue nuevo

1. Confirmar la organización **Imperivm-WarClans**, el proyecto dedicado, el plan, el coste y la región. Conservar el kit y las credenciales de un despliegue existente.
2. Inspeccionar las tablas, las extensiones y los permisos. Aplicar la migración de esta carpeta al proyecto elegido y desplegar `liga-telemetry` con su archivo `handler.mjs`. El receptor comprueba dos credenciales independientes, por eso el archivo `config.toml` desactiva la verificación JWT del intermediario solo para esta función. La clave privilegiada de Supabase se obtiene exclusivamente del entorno de la función. Asegurar que `liga_private` quede fuera de los esquemas expuestos.
3. Ejecutar una única vez `node supabase/prepare.mjs REFERENCIA_DE_20_CARACTERES`. El proceso local guarda el kit en `%LOCALAPPDATA%/ImperivmWarclans/REFERENCIA`. Falla si el directorio ya existe para no perder las claves anteriores. Llevar la clave de lectura a un gestor privado y proteger o retirar la copia de texto. Aplicar `activar.sql`, que contiene solo huellas. No publicar el kit. Para revocar el acceso se sustituye la huella de la finalidad correspondiente.
4. Generar en un directorio de compilación nuevo la DLL con CMake y los dos argumentos de `cmake-publico.txt`. El ticket de escritura es público y revocable. Nunca introducir la clave de lectura, el secreto de Supabase ni la contraseña de Postgres en la DLL. El panel privado `panel.html` se abre como archivo local y requiere la clave de lectura. El navegador la conserva en memoria hasta salir o transcurridos 15 minutos. El panel permite leer datos y descargar diagnósticos. No cambia resultados de la Liga.
5. Validar acceso denegado sin clave, administración, cuota y borrado con datos sintéticos. Comprobar que la tarea `liga-retention` de pg_cron está activa. El detalle se agrupa por día UTC y se retira al alcanzar 30 días de calendario. Los totales se retienen 90 días. La cuota permite 60 solicitudes por origen seudonimizado y minuto. Verificar los encabezados del proxy y las cuotas de infraestructura. Un ticket público no garantiza la autenticidad de un reporte. No usarlo para sanciones.
6. Hacer una partida con dos equipos y un espectador usando la misma DLL. Comparar FPS, latencia, controles de sincronía y tráfico con la opción desactivada y activada. Probar inicio fallido, pausa, caída del receptor, retorno al menú, desync inducido y retroceso en directo. Comprobar que el destino local anterior queda aislado. No publicar hasta completar esta validación.

Las alertas destacan una categoría al repetirse en tres intentos de la misma compilación durante las últimas 24 horas, o al primer desync de simulación o cierre inesperado. Son señales para investigar. La propuesta de prueba se genera mediante reglas. No hay publicación automática de cambios ni comunicación con terceros.
