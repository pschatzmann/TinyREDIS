/**
 * Redis server: you can access it with any Redis client, e.g.
 * redis-cli -h <ip address> set hello world
 */
#if defined(ESP8266)
#include <ESP8266WiFi.h>
#elif defined(ARDUINO_UNOR4_WIFI)
#include <WiFiS3.h>
#else
#include <WiFi.h>
#endif

#include "RedisServer.h"

const char* ssid = "YOUR_SSID";
const char* password = "YOUR_PASSWORD";

WiFiServer wifi(REDIS_PORT);  // or EthernetServer...
RedisDatabase db;
RedisServer<WiFiServer> server(wifi, db);

void setup() {
  Serial.begin(115200);
  WiFi.begin(ssid, password);
#if defined(ESP32)
  WiFi.setSleep(false);  // power save slows down the replies
#endif
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
  }
  Serial.println();
  Serial.print("Redis server: ");
  Serial.println(WiFi.localIP());

  // db.setPassword("secret");
  // db.setMaxMemory(50000);
  server.begin();
}

void loop() { server.doLoop(); }
