#include <FastLED.h>

// ===== Motores =====
#define PIN_Motor_STBY 3
#define PIN_Motor_PWMA 5     // Right
#define PIN_Motor_PWMB 6     // Left
#define PIN_Motor_AIN_1 7
#define PIN_Motor_BIN_1 8

// ===== LED =====
#define LED_PIN 4
#define NUM_LEDS 1
CRGB leds[NUM_LEDS];

// ===== Sensores IR =====
#define PIN_ITR20001_LEFT   A2
#define PIN_ITR20001_MIDDLE A1
#define PIN_ITR20001_RIGHT  A0

// ===== Ultrasonido =====
#define TRIG_PIN 13
#define ECHO_PIN 12

// Umbrales IR (con tus valores: blanco ~40, negro ~800-900)
#define LINE_THRESHOLD 450
#define LINE_MIDDLE_VALUE 180

// ===== Velocidades =====
#define FORWARD 200
#define TURN 200
#define MINI_TURN 130
#define STOP 0
#define SEARCH_SPEED 200

// ===== Búsqueda de línea =====
#define LINE_SEARCH_TIMEOUT_MS 5000

// ===== Ultrasonido (frecuencia/umbrales) =====
#define ULTRA_PERIOD_MS 50        // medir cada 50 ms (20 Hz)
#define OBSTACLE_WARN_CM 50       // a partir de aquí avisamos
#define STOP_MAX_CM 9          // parar en rango [5..8]
#define STOP_MIN_CM 5

// ===== PING (OBLIGATORIO) =====
#define PING_PERIOD_MS 4000
unsigned long lastPingMs = 0;

// ===== Obstáculo: envío periódico =====
#define OBSTACLE_REPORT_PERIOD_MS 200   // como mucho 1 msg cada 200ms
#define OBSTACLE_DELTA_CM 1            // o si cambia >= 1cm
unsigned long lastObstacleReportMs = 0;
int lastObstacleReportedCm = -999;

// ===== Estadísticas línea visible (OPCIONAL) =====
unsigned long irTotal = 0;
unsigned long irLine  = 0;

unsigned long time_start = 0;

// Estados línea
bool wasLineLost = false;
bool searchingLine = false;
unsigned long lineLostTime = 0;

enum SearchDir { DIR_NONE, DIR_LEFT, DIR_RIGHT };
SearchDir lastDir = DIR_NONE;

// Estados obstáculo/vuelta
bool obstacleAnnounced = false;   // (ya no se usa realmente, lo dejo por si lo quieres borrar)
bool lapEnded = false;            // para mandar END_LAP 1 vez

// Ultrasonido timing
unsigned long lastUltraMs = 0;
int lastDistanceCm = -1;

// ---------- Motores ----------
void setMotors(int rightPWM, int leftPWM) {
  rightPWM = constrain(rightPWM, 0, 255);
  leftPWM  = constrain(leftPWM,  0, 255);

  analogWrite(PIN_Motor_PWMA, rightPWM); // Right
  analogWrite(PIN_Motor_PWMB, leftPWM);  // Left
}

// ---------- Medir distancia (cm) con timeout ----------
int readDistanceCm() {
  digitalWrite(TRIG_PIN, LOW);
  delayMicroseconds(2);
  digitalWrite(TRIG_PIN, HIGH);
  delayMicroseconds(10);
  digitalWrite(TRIG_PIN, LOW);

  unsigned long duration = pulseIn(ECHO_PIN, HIGH, 30000UL);
  if (duration == 0) return -1;

  int cm = (int)((duration * 0.0343) / 2.0);
  return cm;
}

// ---------- Esperar mensaje de conexion con el esp32 ----------
void waitForESPConnected() {
  String buf = "";
  unsigned long lastSend = 0;

  // Asegura motores parados
  setMotors(STOP, STOP);

  while (true) {
    // Reenviar CONNECT cada 2 segundos
    if (millis() - lastSend > 2000) {
      Serial.print("{CONNECT}*");
      lastSend = millis();
    }

    while (Serial.available()) {
      char c = (char)Serial.read();
      if (c == '\r' || c == '\n') continue;

      if (c == '*') {
        buf.trim();
        if (buf == "{CONNECTED}") {
          leds[0] = CRGB::Blue; // azul = listo para arrancar
          FastLED.show();
          return;
        }
        buf = "";
      } else {
        buf += c;
        if (buf.length() > 60) buf = "";
      }
    }
  }
}

void setup() {
  Serial.begin(9600);

  // IR
  pinMode(PIN_ITR20001_LEFT, INPUT);
  pinMode(PIN_ITR20001_MIDDLE, INPUT);
  pinMode(PIN_ITR20001_RIGHT, INPUT);

  // LED
  FastLED.addLeds<WS2812, LED_PIN, GRB>(leds, NUM_LEDS);
  FastLED.clear();
  FastLED.show();

  // AZUL desde el arranque: esperando conexión
  leds[0] = CRGB::Blue;
  FastLED.show();

  // Ultrasonido
  pinMode(TRIG_PIN, OUTPUT);
  pinMode(ECHO_PIN, INPUT);

  // Motores
  pinMode(PIN_Motor_STBY, OUTPUT);
  pinMode(PIN_Motor_AIN_1, OUTPUT);
  pinMode(PIN_Motor_BIN_1, OUTPUT);
  pinMode(PIN_Motor_PWMA, OUTPUT);
  pinMode(PIN_Motor_PWMB, OUTPUT);

  digitalWrite(PIN_Motor_STBY, HIGH);
  digitalWrite(PIN_Motor_AIN_1, HIGH);
  digitalWrite(PIN_Motor_BIN_1, HIGH);

  // ====== OBLIGATORIO: no empezar hasta WiFi+MQTT OK ======
  waitForESPConnected();

  // ====== Inicio de vuelta ======
  Serial.print("{START_LAP}*");
  time_start = millis();

  // PING empezando en 0
  lastPingMs = time_start;
  Serial.print("{PING:0}*");

  // Inicializar temporizadores / contadores
  lastObstacleReportMs = time_start;
  lastObstacleReportedCm = -999;

  irTotal = 0;
  irLine  = 0;
}

void loop() {
  if (lapEnded) {
    setMotors(STOP, STOP);
    delay(20);
    return;
  }

  unsigned long now = millis();

  // ====== PING cada 4 segundos (no bloqueante) ======
  if (now - lastPingMs >= PING_PERIOD_MS) {
    unsigned long t = now - time_start;

    Serial.print("{PING:");
    Serial.print(t);
    Serial.print("}*");

    lastPingMs += PING_PERIOD_MS;
  }

  // ====== 1) Ultrasonido: medir cada ULTRA_PERIOD_MS ======
  if (now - lastUltraMs >= ULTRA_PERIOD_MS) {
    lastUltraMs = now;
    int d = readDistanceCm();
    if (d != -1) lastDistanceCm = d;

  /*
    // ====== OBSTÁCULO: reportar SIEMPRE con distancia (sin spamear) ======
    if (lastDistanceCm != -1 &&
        lastDistanceCm <= OBSTACLE_WARN_CM &&
        lastDistanceCm > STOP_MAX_CM) {

      bool timeOk  = (now - lastObstacleReportMs) >= OBSTACLE_REPORT_PERIOD_MS;
      bool deltaOk = (abs(lastDistanceCm - lastObstacleReportedCm) >= OBSTACLE_DELTA_CM);

      if (timeOk || deltaOk) {
        Serial.print("{OBSTACLE_DETECTED:");
        Serial.print(lastDistanceCm);
        Serial.print("}*");

        lastObstacleReportMs = now;
        lastObstacleReportedCm = lastDistanceCm;
      }
    }
    */

    // ====== Zona de parada 5-8 cm ======
    if (lastDistanceCm != -1 &&
        lastDistanceCm >= STOP_MIN_CM &&
        lastDistanceCm <= STOP_MAX_CM) {

      setMotors(STOP, STOP);
      digitalWrite(PIN_Motor_STBY, LOW);

      // Lectura final ya parado (una medición extra)
      delay(100);
      int finalCm = readDistanceCm();

      // ====== VISIBLE_LINE (OPCIONAL) ======
      float visible = 0.0;
      if (irTotal > 0) visible = 100.0f * ((float)irLine / (float)irTotal);

      Serial.print("{VISIBLE_LINE:");
      Serial.print(visible);
      Serial.print("}*");


      // Enviar distancia final exacta
      Serial.print("{OBSTACLE_DETECTED:");
      Serial.print(finalCm);
      Serial.print("}*");

      
      delay(100);

      // END_LAP 1 vez
      unsigned long time_end = millis() - time_start;
      Serial.print("{END_LAP:");
      Serial.print(time_end);
      Serial.print("}*");

      lapEnded = true;
      return;
    }
  }

  // ====== 2) IR: lectura ======
  int leftValue   = analogRead(PIN_ITR20001_LEFT);
  int middleValue = analogRead(PIN_ITR20001_MIDDLE);
  int rightValue  = analogRead(PIN_ITR20001_RIGHT);

  bool lineDetected =
      (leftValue   > LINE_THRESHOLD) ||
      (middleValue > LINE_THRESHOLD) ||
      (rightValue  > LINE_THRESHOLD);

  // Contabilizar lecturas IR para VISIBLE_LINE
  irTotal++;
  if (lineDetected) irLine++;

  // LED obligatorio
  leds[0] = lineDetected ? CRGB::Green : CRGB::Red;
  FastLED.show();

  // ====== 3) Modo búsqueda de línea ======
  if (searchingLine) {
    if (lineDetected) {
      searchingLine = false;
      wasLineLost = false;

      Serial.print("{STOP_LINE_SEARCH}*");
      Serial.print("{LINE_FOUND}*");
    } else {
      if (millis() - lineLostTime > LINE_SEARCH_TIMEOUT_MS) {
        setMotors(STOP, STOP);
        delay(5);
        return;
      }

      if (lastDir == DIR_RIGHT) setMotors(STOP, SEARCH_SPEED);
      else if (lastDir == DIR_LEFT) setMotors(SEARCH_SPEED, STOP);
      else setMotors(STOP, STOP);

      delay(5);
      return;
    }
  }

  // ====== 4) Sigue-línea por estados ======
  if (middleValue > LINE_THRESHOLD) {
    setMotors(FORWARD, FORWARD);
    wasLineLost = false;
  }
  else if (rightValue > LINE_THRESHOLD && middleValue > LINE_MIDDLE_VALUE) {
    setMotors(MINI_TURN, FORWARD);
    wasLineLost = false;
    lastDir = DIR_RIGHT;
  }
  else if (rightValue > LINE_THRESHOLD) {
    setMotors(STOP, TURN);
    wasLineLost = false;
    lastDir = DIR_RIGHT;
  }
  else if (leftValue > LINE_THRESHOLD && middleValue > LINE_MIDDLE_VALUE) {
    setMotors(FORWARD, MINI_TURN);
    wasLineLost = false;
    lastDir = DIR_LEFT;
  }
  else if (leftValue > LINE_THRESHOLD) {
    setMotors(TURN, STOP);
    wasLineLost = false;
    lastDir = DIR_LEFT;
  }
  else {
    setMotors(STOP, STOP);

    if (!wasLineLost) {
      Serial.print("{LINE_LOST}*");
      Serial.print("{INIT_LINE_SEARCH}*");
      wasLineLost = true;

      searchingLine = true;
      lineLostTime = millis();
    }
  }

  delay(5);
}
