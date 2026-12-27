/**
 * Collections which are stored on a Redis server and can be used by multiple
 * devices. To store the data on this device use a RedisLocalConnection instead:
 * see the server-local example.
 */
#if defined(ESP8266)
#include <ESP8266WiFi.h>
#elif defined(ARDUINO_UNOR4_WIFI)
#include <WiFiS3.h>
#else
#include <WiFi.h>
#endif

#include "RedisCollections.h"

const char* ssid = "YOUR_SSID";
const char* password = "YOUR_PASSWORD";
#ifndef REDIS_HOST
#define REDIS_HOST "192.168.1.44"
#endif

WiFiClient wifi;
RedisClient redis(wifi);
RedisValue<long> starts(redis, "starts:kitchen");
RedisMap<String, float> sensors(redis, "sensor:kitchen");
RedisRingBuffer<float> history(redis, "history:kitchen", 100, true);  // the last 100 values
RedisQueue<String> commands(redis, "commands:kitchen");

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

  if (!redis.begin(REDIS_HOST)) Serial.println(redis.lastError());

  Serial.print("Number of starts: ");
  Serial.println(++starts);
}

void loop() {
  float temperature = 20.0f + random(100) / 10.0f;  // replace with your sensor
  sensors["temperature"] = temperature;
  sensors["uptime"] = millis() / 1000;
  if (!history.push_back(temperature)) Serial.println(redis.lastError());

  for (auto& entry : sensors) {
    Serial.print(entry.first);
    Serial.print(": ");
    Serial.println(entry.second);
  }

  float sum = 0;
  std::vector<float> values = history.last(10);
  for (float value : values) sum += value;
  Serial.print("Average: ");
  Serial.println(values.empty() ? 0.0f : sum / values.size());

  // add commands on the PC with: redis-cli rpush commands:kitchen "led on"
  String command;
  while (commands.pop(command)) {
    Serial.print("Command: ");
    Serial.println(command);
  }
  delay(5000);
}
