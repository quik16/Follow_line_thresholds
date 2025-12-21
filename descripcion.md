Implementación – Robot Sigue-Línea con ESP32 + MQTT
---------------------------------------------------

Comunicación Arduino ↔ ESP32 (Puerto Serie)

En mi implementación, la comunicación entre el Arduino y el ESP32 es bidireccional por puerto serie, utilizando un protocolo textual muy simple basado en tramas:

- Cada mensaje empieza con { y termina antes de }
- Todas las tramas finalizan con *
- No uso binario ni JSON en el puerto serie — solo texto simple.

Ejemplos reales del protocolo usado:
```cpp
{CONNECT}*
{CONNECTED}*
{START_LAP}*
{PING:12345}*
{OBSTACLE_DETECTED:23}*
{LINE_LOST}*
{END_LAP:20000}*
```
El ESP32 llama a readFrame() e interpreta los mensajes.
El Arduino monta los mensajes usando Serial.print("{...}*").
No bloqueo el código con delays salvo micro-delays muy pequeños.
Uso millis() para la lógica temporal.

---------------------------------------------------
Seguridad de arranque (Handshake obligatorio)

El robot NO arranca nunca el comportamiento sigue-línea hasta que el ESP32 confirma que tiene:

- WiFi conectado
- Conexión MQTT activa

Esto se consigue mediante un handshake:

Arduino:
- Envía {CONNECT}* cada 2 segundos
- Está parado con LED azul
- Espera un {CONNECTED}*

ESP32:
- Cuando WiFi + MQTT OK → envía {CONNECTED}*

Solo entonces Arduino:
- Envía {START_LAP}*
- Comienza la vuelta

---------------------------------------------------
📡 MQTT

Uso el servidor indicado:

193.147.79.118:21883

El ESP32 publica JSON en el topic:
```cpp
/SETR/2025/3/
```
Todos los JSON incluyen los campos obligatorios:
```cpp
"team_name": "Isaac"
"id": "3"
"action": "..."
```
Campos extra cuando aplica (tiempo, distancia, valor).
La publicación se hace mediante Adafruit_MQTT_Publish.

---------------------------------------------------
Control Sigue-Línea (sin PID)

No uso PID.
Mi control es 100% basado en umbrales y estados lógicos.

Umbrales utilizados:
```cpp
- LINE_THRESHOLD = 450
- LINE_MIDDLE_VALUE = 180
```
Lógica aplicada:

- Si el sensor central ve negro → avanza recto.
- Si solo ve negro un sensor lateral → corrección fuerte.
- Si ve negro lateral + centro alto → corrección suave.
- Si no detecta línea en ninguno → modo búsqueda.

Esto se hace mediante:
```cpp
setMotors(FORWARD, FORWARD);
setMotors(TURN, STOP);
setMotors(STOP, TURN);
setMotors(MINI_TURN, FORWARD);
```
Sin control dinámico, solo PWM fijo.

---------------------------------------------------
LED RGB de estado

Uso un WS2812:
- Azul: esperando conexión con ESP32
- Verde: línea detectada
- Rojo: fuera de línea

---------------------------------------------------
Sensores IR (estadística requerida)

Durante toda la vuelta cuento dos estadísticas:
- lineCount → veces con línea detectada
- noLineCount → veces sin línea

Al final calculo:
```cpp
visible % = (lineCount / (lineCount + noLineCount)) * 100.0
```
Y envío este mensaje MQTT:
```cpp
{"team_name":"Isaac","id":"3","action":"VISIBLE_LINE","value":92.4}
```
---------------------------------------------------
Búsqueda de línea (OPCIONAL implementado)

Cuando pierdo la línea:
- Envío {LINE_LOST}*
- Envío {INIT_LINE_SEARCH}*
- Guardo la última dirección vista (izq/der)
- Giro hacia ese lado con velocidad SEARCH_SPEED

Si la encuentro:
- Envío {STOP_LINE_SEARCH}*
- Envío {LINE_FOUND}*

Si pasan 5 segundos sin éxito → me detengo.

---------------------------------------------------
PING obligatorio cada 4s

Implementado usando millis() sin bloquear:
```cpp
{PING:12345}*
```
Donde 12345 es el tiempo en ms desde START_LAP.
Esto demuestra liveness y estado del robot.

---------------------------------------------------
Ultrasonido (medición real continua)

Uso medición periódica:
- Frecuencia 20 Hz → cada 50 ms

Si detecto distancia ≤ 50 cm → envío OBSTACLE_DETECTED

No spameo: máx. 1 msg cada 200 ms o si cambia ≥ 1 cm

Formato enviado:

```cpp
{"action":"OBSTACLE_DETECTED","distance":23}
```
Aunque esto para el examen no sirve para ir probando tu codigo es una buena opción

---------------------------------------------------
Parada entre 5–8 cm (obligatorio)

Cuando el obstáculo está entre 5 y 8 cm:
- Paro motores
- Deshabilito STBY
- Tomo una medición final parado
- Envío OBSTACLE_DETECTED final con distancia exacta
- Envío END_LAP con tiempo

---------------------------------------------------
Mensaje de fin de vuelta

Solo se envía una vez:

```cpp
{END_LAP:ms}*

ms = millis() - time_start

Ese JSON lo publica el ESP como:

{"action":"END_LAP","time":20876}
```
