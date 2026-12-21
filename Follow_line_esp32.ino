#include <WiFi.h>
#include <WiFiClient.h>
#include "Adafruit_MQTT.h"
#include "Adafruit_MQTT_Client.h" 

// ========= CONFIG =========
static const char* WIFI_SSID = "quik";
static const char* WIFI_PASS = "contrasena";  // NO publiques credenciales

#define MQTT_SERVER   "193.147.79.117"
#define MQTT_PORT     21883

static const char* TEAM_NAME = "Isaac";
static const char* TEAM_ID   = "21";

// TOPIC obligatorio
static const char* MQTT_TOPIC = "/SETR/2025/3/";

// UART hacia Arduino (según tu cableado)
#define RXD2 33
#define TXD2 4

WiFiClient client;
Adafruit_MQTT_Client mqtt(&client, MQTT_SERVER, MQTT_PORT);
Adafruit_MQTT_Publish pub = Adafruit_MQTT_Publish(&mqtt, MQTT_TOPIC);

bool wifi_ok = false;
bool mqtt_ok = false;

// ---------- WiFi ----------
void ensureWiFi() {
  if (WiFi.status() == WL_CONNECTED) {
    wifi_ok = true;
    return;
  }

  wifi_ok = false;

  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASS);

  Serial.println("Connecting WiFi...");
  unsigned long t0 = millis();

  while (WiFi.status() != WL_CONNECTED) {
    delay(250);
    Serial.print(".");
    if (millis() - t0 > 15000) { // 15s timeout
      Serial.println("\nWiFi timeout (15s).");
      return;
    }
  }

  wifi_ok = true;
  Serial.println("\nWiFi connected!");
  Serial.print("IP: ");
  Serial.println(WiFi.localIP());
}

// ---------- MQTT ----------
void ensureMQTT() {
  if (!wifi_ok) { mqtt_ok = false; return; }
  if (mqtt.connected()) { mqtt_ok = true; return; }

  mqtt_ok = false;
  Serial.println("Connecting MQTT...");

  int8_t ret;
  uint8_t retries = 5;

  while ((ret = mqtt.connect()) != 0) {
    Serial.print("MQTT error: ");
    Serial.println(mqtt.connectErrorString(ret));
    mqtt.disconnect();
    delay(500);

    if (--retries == 0) {
      Serial.println("MQTT failed after retries.");
      return;
    }
  }

  mqtt_ok = true;
  Serial.println("MQTT connected!");
  Serial.print("Publishing topic: ");
  Serial.println(MQTT_TOPIC);
}

// Mantener MQTT vivo
void mqttKeepAlive() {
  if (!mqtt.connected()) return;

  mqtt.processPackets(10);

  static unsigned long lastPing = 0;
  if (millis() - lastPing > 5000) {
    if (!mqtt.ping()) {
      Serial.println("MQTT ping failed -> disconnect");
      mqtt.disconnect();
      mqtt_ok = false;
    }
    lastPing = millis();
  }
}

// ---------- Publish ----------
bool publishJson(const String& payload) {
  if (!mqtt_ok) return false;

  char buf[payload.length() + 1];
  payload.toCharArray(buf, payload.length() + 1);

  bool ok = pub.publish(buf);
  Serial.print("PUB: ");
  Serial.print(payload);
  Serial.print(" -> ");
  Serial.println(ok ? "OK" : "FAIL");

  return ok;
}

// ---------- Serie: leer frame terminado en '*' ----------
bool readFrame(String &out) {
  static String acc = "";
  static bool inFrame = false;

  while (Serial2.available()) {
    char c = (char)Serial2.read();
    if (c == '\r' || c == '\n') continue;

    if (!inFrame) {
      if (c == '{') {
        inFrame = true;
        acc = "{";
      }
      continue;  // ignora basura hasta '{'
    }

    if (c == '*') {
      out = acc;
      acc = "";
      inFrame = false;
      out.trim();
      return true;
    }

    acc += c;
    if (acc.length() > 120) {
      acc = "";
      inFrame = false;
    }
  }
  return false;
}


// "{PING:12345}" -> extrae "12345"
bool extractValueAfterColon(const String& msg, String& valueOut) {
  int colon = msg.indexOf(':');
  if (colon < 0) return false;

  int end = msg.indexOf('}', colon);
  if (end < 0) end = msg.length();

  valueOut = msg.substring(colon + 1, end);
  valueOut.trim();
  return true;
}

void sendConnectedToArduino() {
  Serial.println(">> Sending {CONNECTED}* to Arduino");
  Serial2.print("{CONNECTED}*");
}

void setup() {
  Serial.begin(9600);
  Serial.println("ESP32 booting...");

  Serial2.begin(9600, SERIAL_8N1, RXD2, TXD2);
  Serial.println("Serial2 ready (ESP32 <-> Arduino)");

  WiFi.mode(WIFI_STA);
}


void loop() {
  // 1) Mantener WiFi/MQTT (no bloquea indefinidamente)
  ensureWiFi();
  ensureMQTT();
  mqttKeepAlive();

  // 2) Leer mensajes del Arduino por Serial2 (formato ...* )
  String msg;
  if (!readFrame(msg)) {
    delay(2);
    return;
  }

  Serial.print("RX from Arduino: ");
  Serial.println(msg);

  // 3) Handshake
  if (msg == "{CONNECT}") {
    if (wifi_ok && mqtt_ok) sendConnectedToArduino();
    else Serial.println("Handshake requested but WiFi/MQTT not ready yet.");
    return;
  }

  // Si no está conectado aún, ignorar (Arduino debería estar esperando CONNECTED)
  if (!(wifi_ok && mqtt_ok)) {
    Serial.println("Ignoring message: WiFi/MQTT not ready.");
    return;
  }

  // 4) Traducción a JSON según enunciado
  if (msg == "{START_LAP}") {
    publishJson(String("{\"team_name\":\"") + TEAM_NAME + "\",\"id\":\"" + TEAM_ID + "\",\"action\":\"START_LAP\"}");
  }
  else if (msg == "{LINE_LOST}") {
    publishJson(String("{\"team_name\":\"") + TEAM_NAME + "\",\"id\":\"" + TEAM_ID + "\",\"action\":\"LINE_LOST\"}");
  }
  else if (msg == "{INIT_LINE_SEARCH}") {
    publishJson(String("{\"team_name\":\"") + TEAM_NAME + "\",\"id\":\"" + TEAM_ID + "\",\"action\":\"INIT_LINE_SEARCH\"}");
  }
  else if (msg == "{STOP_LINE_SEARCH}") {
    publishJson(String("{\"team_name\":\"") + TEAM_NAME + "\",\"id\":\"" + TEAM_ID + "\",\"action\":\"STOP_LINE_SEARCH\"}");
  }
  else if (msg == "{LINE_FOUND}") {
    publishJson(String("{\"team_name\":\"") + TEAM_NAME + "\",\"id\":\"" + TEAM_ID + "\",\"action\":\"LINE_FOUND\"}");
  }
  else if (msg.startsWith("{PING")) {
    String t = "0";
    extractValueAfterColon(msg, t);
    publishJson(String("{\"team_name\":\"") + TEAM_NAME + "\",\"id\":\"" + TEAM_ID + "\",\"action\":\"PING\",\"time\":" + t + "}");
  }
  else if (msg.startsWith("{END_LAP")) {
    String t = "0";
    extractValueAfterColon(msg, t);
    publishJson(String("{\"team_name\":\"") + TEAM_NAME + "\",\"id\":\"" + TEAM_ID + "\",\"action\":\"END_LAP\",\"time\":" + t + "}");
  }
  else if (msg.startsWith("{OBSTACLE_DETECTED")) {
    String d = "0";
    extractValueAfterColon(msg, d);
    publishJson(String("{\"team_name\":\"") + TEAM_NAME + "\",\"id\":\"" + TEAM_ID + "\",\"action\":\"OBSTACLE_DETECTED\",\"distance\":" + d + "}");
  }
  // NUEVO: VISIBLE_LINE (OPCIONAL)
  else if (msg.startsWith("{VISIBLE_LINE")) {
    String v = "0.0";
    extractValueAfterColon(msg, v);
    publishJson(String("{\"team_name\":\"") + TEAM_NAME + "\",\"id\":\"" + TEAM_ID + "\",\"action\":\"VISIBLE_LINE\",\"value\":" + v + "}");
  }
  else {
    Serial.println("Unknown message (ignored).");
  }

  delay(2);
}
