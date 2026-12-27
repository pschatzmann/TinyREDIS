/**
 * Redis server where the sketch makes its own sensor data available: the
 * RedisLocalConnection allows to use the RedisClient without any network.
 *
 * Check the result with
 * redis-cli -h <ip address> hgetall sensor
 * redis-cli -h <ip address> lrange history 0 -1
 * redis-cli -h <ip address> subscribe sensor
 */
#if defined(ESP8266)
#include <ESP8266WiFi.h>
#elif defined(ARDUINO_UNOR4_WIFI)
#include <WiFiS3.h>
#else
#include <WiFi.h>
#endif

#include "TinyREDIS.h"

const char* ssid = "YOUR_SSID";
const char* password = "YOUR_PASSWORD";

WiFiServer wifi(REDIS_PORT);
RedisDatabase db;
RedisServer<WiFiServer> server(wifi, db);
RedisLocalConnection local(db);
RedisClient redis(local);
unsigned long nextUpdate = 0;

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

  server.begin();
  redis.begin("local");
}

void loop() {
  server.doLoop();

  if (millis() >= nextUpdate) {
    nextUpdate = millis() + 1000;
    float temperature = 20.0f + random(100) / 10.0f;  // replace with your sensor
    redis.hset("sensor", "temperature", temperature);
    redis.hset("sensor", "uptime", millis() / 1000);
    // keep the last 60 values
    redis.lpush("history", temperature);
    redis.ltrim("history", 0, 59);
    redis.publish("sensor", temperature);
  }
}
