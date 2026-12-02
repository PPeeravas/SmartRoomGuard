// Gateway only: STM32 (UART) <-> NETPIE (MQTT). All alarm logic lives on the STM32.
#include <Arduino.h>
#include <WiFi.h>
#include <PubSubClient.h>
#include "secrets.h"  // copy include/secrets.example.h and fill it in

#define LINK_RX 18  // <- Nucleo PA9 (D8)
#define LINK_TX 17  // -> Nucleo PA10 (D2)
HardwareSerial& stm32 = Serial1;

const unsigned long MIN_PUBLISH_MS = 1000;  // distance-only changes: at most 1 publish/s

WiFiClient wifi;
PubSubClient mqtt(wifi);

// ---- STM32 -> NETPIE ----
char lastState[12] = "";
int lastDoor = -1;
unsigned long lastPublishMs = 0;

void handleStatusLine(const String& line) {
  char state[12];
  int door, dist;
  if (sscanf(line.c_str(), "S,%11[^,],%d,%d", state, &door, &dist) != 3) return;  // ignore other lines

  bool important = strcmp(state, lastState) != 0 || door != lastDoor;
  if (!important && millis() - lastPublishMs < MIN_PUBLISH_MS) return;

  char json[96];
  snprintf(json, sizeof json, "{\"data\":{\"state\":\"%s\",\"door\":%d,\"dist\":%d}}", state, door, dist);
  if (mqtt.publish("@shadow/data/update", json)) {
    strcpy(lastState, state);
    lastDoor = door;
    lastPublishMs = millis();
    Serial.printf("pub %s\n", json);
  }
}

void readLink() {
  static String line;
  while (stm32.available()) {
    char c = stm32.read();
    if (c == '\n') {
      line.trim();  // drop '\r'
      handleStatusLine(line);
      line = "";
    } else if (line.length() < 64) {
      line += c;
    }
  }
}

// ---- NETPIE -> STM32 ----
void onMessage(char* topic, byte* payload, unsigned int length) {
  String cmd;
  for (unsigned int i = 0; i < length; i++) cmd += (char)payload[i];
  cmd.trim();
  Serial.printf("%s -> %s\n", topic, cmd.c_str());

  if (cmd == "ARM" || cmd == "DISARM" || cmd == "SILENCE") {
    stm32.printf("C,%s\n", cmd.c_str());
  }
}

void connectMqtt() {
  while (!mqtt.connected()) {
    Serial.println("MQTT connecting...");
    if (mqtt.connect(NETPIE_CLIENT_ID, NETPIE_TOKEN, NETPIE_SECRET)) {
      Serial.println("connected");
      mqtt.subscribe("@msg/cmd");
    } else {
      Serial.printf("failed, rc=%d\n", mqtt.state());
      delay(2000);
    }
  }
}

void setup() {
  Serial.begin(115200);
  stm32.begin(115200, SERIAL_8N1, LINK_RX, LINK_TX);

  WiFi.mode(WIFI_STA);  // station mode: join a network, don't create one
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  Serial.print("Connecting");
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
  }
  Serial.print("\nIP: ");
  Serial.println(WiFi.localIP());

  mqtt.setServer("mqtt.netpie.io", 1883);
  mqtt.setCallback(onMessage);
}

void loop() {
  connectMqtt();
  mqtt.loop();
  readLink();
  while (Serial.available()) stm32.write(Serial.read());  // debug: type C,ARM in the monitor
}
