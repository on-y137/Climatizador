# Climatizador ESP32

Control local de una cámara de humidificación de 100 × 50 × 50 cm (250 L) con depósito inferior de unos 20 L. Dos DHT22 miden el aire, una sonda DS18B20 mide el agua y el ESP32 controla un calentador sumergible y un ventilador. La pantalla y el punto de acceso Wi-Fi funcionan sin router ni Internet.

## Documentación

- [Manual de uso del climatizador (PDF)](documentacion/Manual%20de%20uso%20del%20climatizador.pdf).
- [Construcción](documentacion/construccion/README.md) con conexiones, componentes y carpetas para diagramas y planos.
- [Índice de documentación](documentacion/README.md).

## Guía rápida para el personal

1. Conecta tu celular a **CONF_HUM** con la clave Wi-Fi que te indicó el encargado del equipo. Si el celular avisa que la red carece de Internet, elige permanecer conectado.
2. Abre **[192.168.4.1](http://192.168.4.1)**. Si cambiaste la dirección del equipo, usa la dirección configurada para esa instalación.
3. En **Monitoreo**, revisa la temperatura, la humedad y el estado del calentador y del ventilador. En **Ajustes**, usa la contraseña inicial **`admin`** para guardar los objetivos acordados o sincronizar la hora.
4. En **Historial**, selecciona el periodo y pulsa **Descargar CSV**. Para una revisión de turno, elige un periodo de **6 horas**. Abre el archivo con una hoja de cálculo.

## Compilar y cargar

Instale VS Code y la extensión **PlatformIO IDE**. Abra esta carpeta y use la terminal de PlatformIO. El entorno `esp32dev` usa la plataforma oficial `platformio/espressif32 @ 6.13.0` con Arduino-ESP32 2.0.17. La primera compilación descarga las herramientas. [Versión de la plataforma](https://github.com/platformio/platform-espressif32/releases/tag/v6.13.0)

```sh
pio run -e esp32dev
pio run -e esp32dev -t upload
pio device monitor -b 115200
```

Antes de compilar, revise la [configuración de red](#red-y-clave-de-ajustes). Conecte la placa por un cable USB de datos. Si hay varios puertos, use `--upload-port COMx` o `--port COMx` en el monitor. Compruebe la versión en el mensaje `[ARRANQUE] Climatizador` y que el tamaño de flash sea `4194304` bytes. Durante la puesta en marcha mantenga el calentador desconectado. Si la placa no entra en modo de carga, use el botón BOOT según su modelo.

Al pasar de la versión 1.2.1 a la 1.3.0, haga una carga por USB con `upload` para instalar la nueva tabla de particiones. NVS y LittleFS conservan sus direcciones y tamaños. La interfaz de `data/` va incluida en `firmware.bin`.

En una placa nueva con LittleFS vacío, inicialice el sistema de archivos una vez con `pio run -e esp32dev -t uploadfs`. Ese comando escribe la imagen completa de LittleFS y borra cualquier historial existente.

| Partición | Dirección | Tamaño |
| --- | --- | --- |
| NVS | `0x9000` | 20 KiB |
| Selección del firmware al arrancar (`otadata`) | `0xe000` | 8 KiB |
| Firmware (`ota_0`) | `0x10000` | 1 MiB |
| Firmware (`ota_1`) | `0x110000` | 1 MiB |
| LittleFS, etiqueta `spiffs` | `0x210000` | 1 984 KiB |

La tabla termina en `0x400000`. La partición `otadata` se inicializa con `boot_app0.bin` durante la carga por USB. La herramienta de imagen espera la etiqueta `spiffs` para la partición LittleFS. Se fijaron Adafruit DHT sensor library 1.4.6, Adafruit Unified Sensor 1.1.15 y OneWire 2.3.8. El firmware usa WiFi, Wire, Preferences y LittleFS del framework y el servidor `esp_http_server` de ESP-IDF. El DS18B20 usa directamente las operaciones de OneWire con CRC y conversión asíncrona. El LCD escribe al PCF8574 mediante Wire.

## Actualización y diagnóstico por Wi-Fi

1. Compile la nueva versión con `pio run -e esp32dev`.
2. Conéctese a la red Wi-Fi del equipo y abra el panel. En **Ajustes**, despliegue **Actualizar firmware por Wi-Fi**.
3. Seleccione `.pio/build/esp32dev/firmware.bin`, ingrese la contraseña de ajustes y pulse **Actualizar**. Durante la carga, ambos relés quedan apagados. El ESP32 valida el archivo y se reinicia al completar la actualización.
4. Vuelva a conectarse a la red del equipo, recargue el panel y compruebe la versión al pie. Si necesita las horas del historial de las nuevas muestras, pulse **Sincronizar hora**.

Para ver en vivo los mensajes de diagnóstico, abra una terminal de PlatformIO mientras esté conectado al Wi-Fi del equipo:

```sh
pio device monitor --port socket://192.168.4.1:2323
```

Use la IP configurada y el valor de `PuertoMonitorWifi` en [include/config.h](include/config.h). El puerto admite un monitor a la vez y muestra los registros del programa, incluidos los mensajes recientes conservados en memoria. Es de solo lectura y se desconecta durante un reinicio. Los mensajes del cargador de arranque están disponibles por USB.

## Red y clave de ajustes

La compilación usa los valores de [include/config_red_ejemplo.h](include/config_red_ejemplo.h) cuando no existe `include/config_red_local.h`. Para configurar una instalación, copie el archivo de ejemplo a `include/config_red_local.h` y edite la copia. Git ignora ese archivo local.

- `ApName` y `ApPassword` definen el nombre y la clave de Wi-Fi. El ejemplo usa `CONF_HUM` y `climatizador-demo`.
- `AdminPassword` define la contraseña para guardar ajustes, calibrar, sincronizar la hora y actualizar el firmware. El ejemplo usa `admin`.
- `IpPuntoAcceso` y `MascaraPuntoAcceso` definen la dirección y la máscara. La dirección de ejemplo es `192.168.4.1`.
- `NombreEquipo` define el nombre local. Con el valor de ejemplo se accede mediante `climatizador.local` en dispositivos compatibles con mDNS.

Los cambios de red o contraseña se aplican al recompilar y cargar el firmware. Los ajustes de operación guardados desde el panel se almacenan en NVS. La red admite hasta cuatro equipos conectados y el panel actualiza las lecturas cada tres segundos. [Documentación de mDNS](https://docs.espressif.com/projects/esp-idf/en/v4.4.7/esp32/api-reference/protocols/mdns.html)

### Consignas y control

| Parámetro | Inicial | Rango web |
| --- | --- | --- |
| Tope operativo del agua | 30,0 °C | 20,0–38,0 °C |
| Temperatura del aire | 27,0 °C | 18,0–35,0 °C |
| Humedad relativa interior | 80,0 % | 50,0–90,0 % |

El agua actúa como tope operativo. La calefacción se solicita con demanda de temperatura o humedad interior. Las histéresis iniciales son 0,5 °C en agua y aire, y 2 puntos porcentuales de humedad. El límite operativo del aire usa la lectura más alta y el objetivo más 0,6 °C. El límite normal para calentar por humedad usa el promedio y el objetivo más 3 puntos. Un promedio de 95 % HR apaga el calentador. La protección térmica del agua parte de 33 °C y sube cuando el tope configurado más 2 °C supera ese valor. La del aire parte de 32 °C y sube cuando el objetivo más 3 °C lo supera. Use el termostato del calentador como limitación local adicional y ajuste los rangos del firmware a la ficha del modelo concreto.

La falla confirmada del sensor en el agua, la pérdida de toda temperatura interior utilizable, la discrepancia confirmada entre DHT22 y la sobretemperatura de seguridad apagan el calentador. Una diferencia de temperatura de 3 °C se confirma con tres pares de lecturas nuevas. Durante la confirmación se usan las últimas temperaturas comparables si siguen vigentes. Una diferencia de humedad entre extremos genera solo un aviso desde 25 puntos porcentuales, configurable en `AvisoDiferenciaHumedadPp`. Tras recuperar las condiciones válidas se exigen 10 s estables. El mínimo de apagado del calentador es de 60 s, también al iniciar. El mínimo de encendido es de 30 s y cede ante topes o fallas. El calentador puede seguir encendido mientras haya demanda y las lecturas se mantengan dentro de los límites. Un objetivo pendiente durante 45 min genera un aviso.

Hasta dos fallos de comunicación consecutivos conservan la última lectura válida, con un máximo de 8,5 s de antigüedad en el agua y 10 s en los DHT22. El panel muestra el reintento y el contador aumenta. Al tercer fallo o al vencer el plazo se deja de usar esa lectura. Para encender el calentador se exige una lectura confirmada del agua y temperatura de al menos un DHT22. Una lectura válida que alcanza la protección de sobretemperatura apaga el calentador de inmediato.

En **Ajustes → Calibración de sensores**, hay una fila para cada medición. Puede guardar la corrección y la casilla **Usar** con la contraseña de ajustes. El rango es de −25 a +25 puntos porcentuales para la humedad y de −5 a +5 °C para la temperatura, con un decimal. Inicialmente todas las mediciones están activas y las correcciones valen cero. Al desmarcar una medición se excluye del panel, del LCD, de la regulación y del historial nuevo. El calentador necesita la temperatura del agua y al menos una temperatura interior activas y utilizables. El control, las protecciones y el historial usan los valores corregidos de las mediciones activas. El panel de calibración muestra las lecturas originales para poder compararlas.

Si falta temperatura, el calentador y el ventilador pueden funcionar juntos para calentar y evacuar humedad. En ese caso el ventilador se solicita al alcanzar el objetivo de humedad más 3 puntos. Con la temperatura satisfecha se solicita al alcanzar el objetivo de humedad más 5 puntos. Una lectura local corregida de 95 % HR también solicita ventilación y, para poder calentar por frío en ese caso, exige ambos DHT22 utilizables y el relé del ventilador activo. El promedio y la lectura local tienen histéresis independientes. El ventilador por exceso de calor tiene prioridad y se solicita cuando la temperatura interior más alta alcanza el objetivo más 1 °C. Se usa un tiempo mínimo de reposo de 30 s del ventilador. Una lectura interior confiable que alcanza la protección térmica permite ventilar de inmediato, incluso si el sensor en el agua falla. Para evacuar calor o humedad, el aire debe tener una salida y una entrada de reposición.

Los tiempos y límites fijos están en [include/config.h](include/config.h). Los valores por defecto de histéresis viven en `Settings` en [include/validation.h](include/validation.h). La estructura versionada de NVS conserva esas opciones junto con las consignas. Para incorporar otros valores por defecto a una instalación existente, actualice la versión de la estructura en `src/settings_store.cpp`. Esa actualización restaura las consignas de fábrica al cargar el nuevo firmware. El LCD solo muestra temperatura interior, temperatura del agua y humedad. Usa guiones en mediciones inválidas y el símbolo de grado de la ROM A00 de HD44780.

El LCD muestra las temperaturas en la primera fila y la humedad en la segunda. `LcdSingleLine = true` permite volver al formato compacto de una fila si el LCD ofrece mejor contraste en ese modo a 3,3 V.

### Historial y reloj

En **Ajustes → Historial de avisos**, debajo de **Calibración de sensores**, se muestran los últimos diez avisos de **Control automático**. El equipo registra cada aviso al aparecer aunque el panel esté cerrado. La hora se muestra cuando estaba sincronizada al registrar el aviso. Los cambios se agrupan durante un máximo de 30 segundos antes de guardarse en NVS. El equipo también guarda los avisos pendientes antes de reiniciar por una actualización OTA.

Se registra una muestra cada cinco minutos. Hay 72 segmentos de hasta 12 registros binarios de 32 bytes. Se conservan hasta 864 registros y, después de llenar el anillo, al menos 853 en funcionamiento normal. El contenido ocupa hasta 27 KiB más bloques y metadatos de LittleFS. Se escribe un segmento temporal, se confirma con `fsync` y se publica con un renombrado. Al arrancar se descarta el temporal, se revisan las secuencias y el CRC-32 y se recuperan los registros completos. Los errores de montaje o escritura se registran y el control continúa. Las consultas recuperan solo los segmentos necesarios.

El CSV admite 1, 6, 12 o 24 horas de funcionamiento observado. El máximo de 24 horas son hasta 289 muestras contando ambos extremos. El servidor usa un búfer de aproximadamente 1,3 KiB y envía los registros por bloques con un límite de tiempo de 6 s entre comprobaciones de envío. La tarea de control funciona por separado. El CSV incluye hora peruana cuando está disponible, lecturas, estado de los equipos y validez de los sensores. Las columnas sin datos quedan vacías, incluido el estado del ventilador en muestras de versiones anteriores.

El navegador puede enviar la hora de su dispositivo. El ESP32 la conserva durante el funcionamiento a partir de su temporizador interno. La interfaz presenta fechas en la zona `America/Lima` (UTC−5). Los registros previos a la sincronización conservan fecha ausente. Después de un corte, sincronice de nuevo. El eje usa los minutos de funcionamiento observados para evitar reordenamientos por correcciones de reloj y reinicios. Los intervalos con el equipo apagado y el tiempo entre el último registro y un corte no se pueden reconstruir sin un RTC o una fuente horaria externa. Las gráficas cortan la línea al detectar reinicio, muestras inválidas o huecos largos. Seleccione un punto para ver su fecha y hora cuando estén disponibles.

En **Escala vertical**, **Automática** se ajusta a las lecturas y **Desde 0** incluye el cero en el eje, conservando las temperaturas negativas que pueda haber. Al tocar un punto, su valor aparece junto al marcador y debajo de las gráficas se muestra el detalle de la muestra.

### API local

| Método y ruta | Contenido |
| --- | --- |
| `GET /`, `/style.css`, `/app.js` | Interfaz incluida en el firmware |
| `GET /api/status` | Medidas, hora, sensores, calentador, ventilador y servicios |
| `GET /api/notices` | Hasta diez avisos, del más reciente al más antiguo |
| `GET /api/settings` | Consignas, rangos e histéresis vigentes. `maxOnMinutes: 0` indica encendido continuo según demanda. |
| `POST /api/settings` | Objeto JSON con los números `water`, `air` y `humidity` |
| `GET /api/calibration` | Correcciones y rangos permitidos |
| `POST /api/calibration` | Objeto JSON con `dht1` y `dht2` en puntos porcentuales, `temp1`, `temp2` y `water` en °C, y `enabled` con los bits 1, 2, 4, 8 y 16 de esas cinco mediciones |
| `GET /api/history?hours=1` | Periodos de 1, 6, 12, 24 o 48 h |
| `GET /api/history.csv?hours=6` | Descarga para periodos de 1, 6, 12 o 24 h |
| `POST /api/clock` | Objeto JSON con el entero `epoch` en segundos Unix |
| `POST /api/firmware` | Archivo `firmware.bin` enviado como `application/octet-stream` |

Las escrituras requieren `X-Admin-Key`. Los ajustes y la hora usan `Content-Type: application/json`. El servidor valida tamaño, campos, tipos y rangos, limita intentos de contraseña fallidos y comprueba el origen local. Las respuestas de historial incluyen `now` en segundos de funcionamiento y cada muestra es `[segundos, epoch, aire, agua, HR, flags]`. Las mediciones y fechas ausentes son `null`. Los bits 0–5 indican DHT1 válido, DHT2 válido, DS18B20 válido, calentador encendido, primer registro del arranque y discrepancia, respectivamente. El bit 6 indica ventilador encendido y el 7 indica que su estado se registró.

## Diagnóstico y pruebas

- Monitor serie a 115200 baudios. Busque `[ARRANQUE]` para identificar la versión, la placa y la causa del último reinicio. `[SENSORES]` identifica qué sensor responde o falla. `[CONTROL]` indica por qué se encendieron o apagaron el calentador y el ventilador e imprime las lecturas y metas. `[WIFI]`, `[HTTP]`, `[LCD]`, `[NVS]` e `[HISTORIAL]` identifican cada servicio. El diagnóstico periódico sale cada 10 s y se ajusta en `include/config.h`. Active nivel `Debug` en `include/logging.h` para registrar cada escritura del historial.
- Si ve mensajes como «Botón presionado», confirme el puerto USB y el texto de versión después de cargar el proyecto. El firmware del climatizador no lee botones. Si Windows indica que el puerto está ocupado, cierre el otro monitor serie que lo esté usando antes de abrirlo de nuevo.
- Si el LCD queda en blanco, compruebe alimentación, contraste, niveles I²C, mapa del adaptador y dirección 0x27 o 0x3F. Si faltan mediciones, revise pinout, alimentación, pull-ups, salpicaduras y cableado. Con el DS18B20 compruebe que VDD esté conectado. Su valor de arranque de 85 °C se descarta en esta instalación.
- Si el historial está ausente, compruebe el montaje de LittleFS en el monitor. En una placa nueva con la partición vacía, inicialícela con `uploadfs`.
- Si el relé está apagado con una consigna pendiente, revise el modo de control, la sonda, la discrepancia, los márgenes y los tiempos mínimos. El estado del contacto y del termostato se comprueba físicamente.
- Ejecute las pruebas de escritorio con `pio test -e native` y un compilador GCC/C++ disponible en PATH. Cubren prioridades, sensores inválidos, temporizadores, JSON, CRC, registros parciales y rotación del anillo.
- En banco, con una carga de prueba de baja tensión, compruebe polaridad y transitorios, pérdida y recuperación de cada sensor, fallo del LCD, acceso desde varios clientes y retención de consignas tras reset. Corrobore el historial tras interrupciones durante una escritura y la capacidad de recuperación de la red. Después compruebe la respuesta térmica y las protecciones del montaje antes de utilizarlo con animales.
