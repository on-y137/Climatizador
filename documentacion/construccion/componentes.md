# Lista de componentes

Componentes del montaje de referencia. Complete las marcas, los modelos y las medidas según los planos del equipo construido.

| Cantidad | Componente | Referencia del montaje |
| --- | --- | --- |
| 1 | ESP32 DevKit | 30 pines, 4 MiB de flash y fuente USB regulada. |
| 2 | DHT22 | Sensores de temperatura y humedad del aire. Cada uno requiere una resistencia de pull-up si su módulo carece de ella. |
| 1 | DS18B20 impermeable | Sensor en el agua, de tres hilos, con resistencia de pull-up de 4,7 kΩ. |
| 1 | LCD 16×2 | Compatible con HD44780, con adaptador I²C PCF8574 o PCF8574A. La interfaz de niveles depende del módulo y de su tensión de alimentación. |
| 2 canales | Relé | Entradas compatibles con la lógica de 3,3 V del ESP32. Los contactos y el aislamiento se seleccionan según la carga. |
| 1 | Ventilador | 9 cm, nominal de 12 V. En el montaje de referencia se alimenta con 5 V para reducir el ruido. |
| 1 | Calentador sumergible | Calentador de acuario con termostato. 50 W es la potencia de referencia. |

Consulte los valores de las resistencias y la asignación de pines en [Conexiones](README.md#conexiones).
