# Construcción del climatizador

- [Lista de componentes](componentes.md) del montaje de referencia.
- [Diagramas](diagramas/) para los esquemas eléctricos y de conexiones.
- [Planos](planos/) para los archivos con dimensiones y detalles de montaje.

## Conexiones

| Señal | GPIO | Conexión de baja tensión |
| --- | --- | --- |
| DHT22 #1 DATA | 17 | VCC a 3,3 V, GND común y pull-up de 4,7–10 kΩ de DATA a 3,3 V si el módulo carece de ella. |
| DHT22 #2 DATA | 18 | Conexión equivalente con su propio pull-up. |
| DS18B20 DQ | 16 | VDD a 3,3 V, GND común y pull-up de 4,7 kΩ entre DQ y 3,3 V. Compruebe el pinout del cable. |
| Entrada del relé del calentador | 27 | Entrada compatible con lógica de 3,3 V. |
| Entrada del relé del ventilador | 26 | Entrada compatible con lógica de 3,3 V. El ventilador se alimenta desde la fuente de 5 V por los contactos del relé. |
| LCD SDA | 21 | SDA en el lado de 3,3 V de la interfaz I²C. |
| LCD SCL | 22 | SCL en el lado de 3,3 V de la interfaz I²C. |

En [include/pins.h](../../include/pins.h), los identificadores empiezan por `Gpio`, por ejemplo `GpioDatosSondaAgua` y `GpioReleVentilador`. `ReleCalentadorActivoEnAlto` y `ReleVentiladorActivoEnAlto` configuran la polaridad de cada relé. Ambos quedan activos en LOW por defecto. `DireccionI2cPantalla` configura la dirección del LCD (0x27 inicial, 0x3F según el módulo). El adaptador LCD usa el mapeo P0=RS, P1=RW, P2=E, P3=luz y P4–P7=D4–D7. El pin de luz se considera activo en HIGH. Si un módulo funciona a 5 V, compruebe a qué tensión van sus pull-ups. La entrada de un PCF8574 alimentado a 5 V requiere al menos 0,7 × VCC para un nivel alto garantizado. Use un adaptador bidireccional con pull-ups del lado ESP32 a 3,3 V y del lado LCD a su VCC. [Ficha PCF8574](https://www.ti.com/lit/ds/symlink/pcf8574.pdf)

Para el ventilador, conecte el positivo de una fuente regulada de 5 V a COM, el contacto normalmente abierto (NO) al positivo del ventilador y el negativo del ventilador al retorno de la fuente. GPIO26 controla la entrada del módulo de relé. Revise la tensión mínima de arranque de su ventilador y confirme varios arranques en frío a 5 V. El panel indica la orden de encendido del relé. La comprobación del giro y del flujo de aire se hace en el equipo físico. [Ejemplo de ficha de un ventilador de 12 V con arranque a 7 V](https://cdn.noctua.at/media/6c1b645e/Noctua%20NF-P12%20Specification.pdf#page=4)

Alimente la bobina del relé con su fuente nominal. Algunos módulos activos en LOW elevan IN a 5 V o se activan con 3,3 V en la entrada. Compruebe el esquema antes de conectarlo. Si la interfaz carece de aislamiento galvánico, comparta la referencia de GND de baja tensión. Mantenga los DHT22 en dos posiciones representativas, alejados de salpicaduras y condensación directa. Coloque la sonda en el agua, separada del calentador y en una posición donde mida el depósito representativamente. [Ficha DS18B20](https://www.analog.com/media/en/technical-documentation/data-sheets/ds18b20.pdf)

## Seguridad de la instalación

- Use los contactos normalmente abiertos de un relé con aislamiento adecuado. Verifique que permanezca desenergizado con el ESP32 apagado, en reset o en modo de carga. La entrada del módulo debe quedar en su nivel inactivo durante esos estados. Dimensione un pull-up hacia la tensión lógica admisible para activo en LOW o un pull-down para activo en HIGH, o implemente esa función en el driver.
- El GPIO puede estar en alta impedancia antes de que arranque el firmware. Mida el comportamiento del relé con una carga de prueba de baja tensión durante encendido, reset, brownout y programación. El estado que muestra la web es el del mando. Contactos pegados u otros fallos externos requieren una protección eléctrica independiente. [Ficha ESP32](https://documentation.espressif.com/esp32_datasheet_en.html)
- Encargue a personal calificado el circuito de red, la separación de baja tensión, la protección diferencial y de sobrecorriente, la puesta a tierra cuando corresponda y la envolvente que mantenga conexiones fuera de humedad y salpicaduras. Desenergice la instalación antes de intervenirla o reponer agua. Respete el nivel mínimo de inmersión y el tiempo de enfriamiento del fabricante.
- La sonda de temperatura y el límite de encendido por tiempo carecen de capacidad para detectar nivel bajo de agua. Use un calentador con protección independiente contra funcionamiento en seco o un corte externo por nivel si el equipo va a quedar sin supervisión. Mantenga el calentador y sus cables fuera del alcance de los animales.
- Los límites de firmware son límites iniciales de ingeniería. Revise con un profesional las condiciones apropiadas para los animales y ajuste el sistema a las especificaciones del calentador concreto. El calor residual puede elevar la temperatura después de abrir el relé.
