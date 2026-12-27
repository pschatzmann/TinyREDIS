/**
 * Redis server which stores the data on a SD card: the data is still available
 * after a restart. The RAM is used as cache.
 */
#include <SD.h>
#include <SPI.h>
#if defined(ESP8266)
#include <ESP8266WiFi.h>
#elif defined(ARDUINO_UNOR4_WIFI)
#include <WiFiS3.h>
#else
#include <WiFi.h>
#endif

// must be after SD.h
#include "RedisServer.h"

const char* ssid = "YOUR_SSID";
const char* password = "YOUR_PASSWORD";
const int sdChipSelectPin = 5;

WiFiServer wifi(REDIS_PORT);
RedisFileStorage<SDClass> storage(SD, "/redis");
RedisDatabase db(storage);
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

  while (!SD.begin(sdChipSelectPin)) {
    Serial.println("SD initialization failed");
    delay(1000);
  }

  // db.setCached(false);     // do not keep any values in RAM
  // db.setWriteDelay(5000);  // collect the changes for 5 seconds
  while (!db.begin()) {
    Serial.println("Could not open the database");
    delay(1000);
  }
  server.begin();
}

void loop() { server.doLoop(); }
