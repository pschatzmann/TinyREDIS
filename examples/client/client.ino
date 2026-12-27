/**
 * Redis client: writes and reads some values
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

WiFiClient wifi;  // or EthernetClient, WiFiClientSecure...
RedisClient redis(wifi);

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

  // redis.setPassword("secret");
  if (!redis.begin(REDIS_HOST)) {
    Serial.println(redis.lastError());
  }
}

void loop() {
  redis.set("message", "Hello from Arduino", 60);  // expires after 60 seconds
  Serial.println(redis.get("message").c_str());

  RedisReply counter = redis.incr("counter");
  if (counter) {
    Serial.println((long)counter.toInt());
  } else {
    Serial.println(redis.lastError());
  }

  // any command can be executed
  redis.command("HSET", "sensor", "temperature", 21.5, "humidity", 60);
  for (const RedisReply& item : redis.command("HGETALL", "sensor")) {
    Serial.println(item.c_str());
  }
  delay(5000);
}
