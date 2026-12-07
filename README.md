# Climatizador ESP32

Controlador para una cámara de humidificación. Dos DHT22 miden la temperatura y la humedad del aire, y un DS18B20 mide la temperatura del agua. El ESP32 acciona por relé un calentador sumergible y un ventilador. Las mediciones se consultan en la pantalla LCD de dos líneas y en el panel web por Wi-Fi local.

## Documentación

- [Manual de uso (PDF)](documentacion/Manual%20de%20uso%20del%20climatizador%20-%20para%20compartir.pdf) con capturas anotadas del panel.
- [Plano de dimensiones (PDF)](documentacion/construccion/planos/Dimensiones%20Climatizador.pdf).
- [Plano de partes (PDF)](documentacion/construccion/planos/Partes%20Climatizador.pdf).

## Uso del panel

1. Conéctate al Wi-Fi del equipo. La configuración de ejemplo usa la red **CONF_HUM** y la clave `climatizador-demo`. Si el celular avisa que la red no tiene Internet, elige permanecer conectado.
2. Abre [192.168.4.1](http://192.168.4.1) o, si tu dispositivo admite mDNS, [climatizador.local](http://climatizador.local). Si la instalación usa otra configuración de red, usa la dirección de ese equipo.
3. En **Monitoreo**, revisa las mediciones y el motivo que muestra **Control automático**. En **Ajustes**, usa la contraseña del equipo para guardar objetivos, calibrar los sensores o sincronizar la hora. La contraseña del ejemplo es `admin`.

## Control automático e historial

| Ajuste del panel | Valor de fábrica | Rango |
| --- | --- | --- |
| Temperatura máxima del agua | 30,0 °C | 20 a 38 °C |
| Objetivo de temperatura interior | 27,0 °C | 18 a 35 °C |
| Objetivo de humedad interior | 80,0 % HR | 50 a 90 % HR |

- El calentador sube la temperatura del agua y favorece la evaporación. Puede seguir encendido mientras haya demanda y las lecturas estén dentro de los límites. Después de apagarse, espera al menos un minuto para volver a encenderse.
- El ventilador extrae aire cuando hay exceso de calor o humedad. Puede funcionar junto con el calentador cuando falta calor y sobra humedad. Una diferencia de humedad entre ambos sensores genera un aviso desde 25 puntos porcentuales.
- Ante un fallo de lectura, el equipo puede conservar temporalmente el último valor válido. Para calentar se necesita una lectura utilizable de la temperatura del agua y al menos una de la temperatura interior. En **Calibración de sensores** puedes corregir o excluir cada medición. Los cambios se guardan y se aplican al control y a los registros nuevos.
- El equipo registra una muestra cada cinco minutos. En **Historial** puedes ver hasta 48 horas de funcionamiento y descargar en CSV periodos de 1, 6, 12 o 24 horas. **Historial de avisos**, en **Ajustes**, conserva los últimos diez avisos del control automático.
- Pulsa **Sincronizar hora** después de reiniciar si necesitas fecha y hora en los registros nuevos. Las muestras anteriores a la sincronización conservan su tiempo de funcionamiento.

## Configuración de red

Para personalizar una instalación, copia [include/config_red_ejemplo.h](include/config_red_ejemplo.h) a `include/config_red_local.h`. En la copia define el nombre y la clave de Wi-Fi (`ApName`, `ApPassword`), la contraseña de ajustes (`AdminPassword`), la IP (`IpPuntoAcceso`) y el nombre local (`NombreEquipo`). Git ignora el archivo local. Los cambios se aplican al recompilar y cargar el firmware.

## Compilar y cargar por USB

Usa un ESP32 DevKit con 4 MiB de flash y la extensión **PlatformIO IDE** de VS Code. El entorno `esp32dev` usa la plataforma oficial `platformio/espressif32` fijada en [platformio.ini](platformio.ini).

Conecta la placa con un cable USB de datos y ejecuta el siguiente comando en la terminal de PlatformIO.

```sh
pio run -e esp32dev -t upload
```

Si la partición LittleFS está vacía, ejecuta `pio run -e esp32dev -t uploadfs` para habilitar el historial. Este comando sobrescribe el sistema de archivos y borra los registros que contenga. El panel web viene incluido en `firmware.bin`. Si la placa tiene una tabla de particiones diferente, carga por USB para instalar la del proyecto antes de usar OTA. [Tabla de particiones](partitions.csv)

## Actualización por Wi-Fi (OTA)

1. Compila con `pio run -e esp32dev`.
2. En el panel, abre **Ajustes → Actualizar firmware por Wi-Fi**. Selecciona `.pio/build/esp32dev/firmware.bin`, ingresa la contraseña y pulsa **Actualizar**.
3. Mantén el equipo alimentado. Durante la carga se apagan ambos relés. Después del reinicio, vuelve a conectarte al Wi-Fi del equipo y comprueba la versión al pie del panel.

La carga por Wi-Fi actualiza el firmware y la interfaz web incluida, y conserva el historial de LittleFS.

## Diagnóstico y pruebas

Desde la terminal de PlatformIO, puedes abrir el monitor por USB a 115200 baudios o por Wi-Fi desde la red del equipo. Para Wi-Fi, sustituye la IP del ejemplo si la cambiaste.

```sh
pio device monitor -b 115200
pio device monitor --port socket://192.168.4.1:2323
```

`[ARRANQUE]` muestra la versión y la causa del reinicio. `[SENSORES]` muestra las lecturas y los errores. `[CONTROL]` explica el estado del calentador y el ventilador. Para ejecutar las pruebas de escritorio con GCC y C++17, usa `pio test -e native`.
