/**
 * Redis client which receives messages. You can send them with
 * redis-cli -h <server> publish led on
 */
#if defined(ESP8266)
#include <ESP8266WiFi.h>
#elif defined(ARDUINO_UNOR4_WIFI)
#include <WiFiS3.h>
#else
#include <WiFi.h>
#endif

#include "RedisClient.h"

const char* ssid = "YOUR_SSID";
const char* password = "YOUR_PASSWORD";
#ifndef REDIS_HOST
#define REDIS_HOST "192.168.1.44"
#endif

WiFiClient wifi;
RedisClient redis(wifi);

void onMessage(const std::string& channel, const std::string& message) {
  Serial.print(channel.c_str());
  Serial.print(": ");
  Serial.println(message.c_str());
}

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
  redis.onMessage(onMessage);
}

void loop() {
  // subscribe again after the connection was lost
  if (!redis.doLoop()) {
    if (redis.begin(REDIS_HOST) && redis.subscribe("led")) {
      Serial.println("waiting for messages...");
    } else {
      Serial.println(redis.lastError());
      delay(1000);
    }
  }
}
