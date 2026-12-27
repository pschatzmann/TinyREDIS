// Server for the interoperability tests. It is configured with the environment:
// REDIS_TEST_PORT, REDIS_TEST_DIR (directory for the files, optional) and
// REDIS_TEST_CACHED (0 or 1)
#include <SD.h>
#include <WiFi.h>
#include <WiFiServer.h>

#include "RedisServer.h"

int main() {
  const char* port = getenv("REDIS_TEST_PORT");
  const char* dir = getenv("REDIS_TEST_DIR");
  const char* cached = getenv("REDIS_TEST_CACHED");
  WiFiServer network(port != nullptr ? atoi(port) : REDIS_PORT);
  RedisFileStorage<SDClass> storage(SD, dir != nullptr ? dir : "");
  RedisDatabase memory, files(storage);
  RedisDatabase& db = dir != nullptr ? files : memory;
  db.setCached(cached == nullptr || atoi(cached) != 0);
  if (!db.begin()) return 1;
  RedisServer<WiFiServer> server(network, db);
  server.begin();
  while (true) server.doLoop();
}
