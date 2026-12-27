/**
 * Provides the database via Serial, so that a microcontroller can be compared
 * with the official Redis server without any WiFi network: on the PC we use
 * ../serial_proxy.py which forwards TCP connections.
 *
 * Frames in both directions: 0x7E, type, connection, length (2 bytes), data
 */
#include <SD.h>
#include <SPI.h>
#include <sys/time.h>

#include "TinyREDIS.h"

// SD pins of the AI Thinker AudioKit
const int sdClk = 14, sdMiso = 2, sdMosi = 15, sdCs = 13;
const char* dir = "/redis-serial-test";
const int maxConnections = 4;

void sendFrame(char type, uint8_t connection, const uint8_t* data, size_t len) {
  uint8_t header[] = {0x7E, (uint8_t)type, connection, (uint8_t)(len >> 8), (uint8_t)len};
  Serial.write(header, sizeof(header));
  if (len > 0) Serial.write(data, len);
}

/// Sends the replies of a connection as frames
class FramePrint : public Print {
 public:
  size_t write(uint8_t c) override { return write(&c, 1); }
  size_t write(const uint8_t* data, size_t len) override {
    sendFrame('D', connection, data, len);
    return len;
  }
  uint8_t connection = 0;
};

RedisFileStorage<SDClass> storage(SD, dir);
RedisDatabase* db = nullptr;
FramePrint prints[maxConnections];
RedisConnection* connections[maxConnections] = {};
uint8_t buffer[1024];

/// Selects the database: m = memory, c = SD with cache, f = SD without cache,
/// x = delete the test directory
void selectMode(char mode) {
  char msg[160];
  bool ok = db == nullptr;
  if (ok && mode != 'm') {
    SPI.begin(sdClk, sdMiso, sdMosi, sdCs);
    ok = SD.begin(sdCs, SPI);
  }
  uint32_t start = millis();
  if (ok) {
    db = mode == 'm' ? new RedisDatabase() : new RedisDatabase(storage);
    db->setCached(mode != 'f');
    ok = db->begin();
  }
  if (ok && mode == 'x') {
    RedisLocalConnection local(*db);
    local.connect("", 0);
    local.print("FLUSHALL\r\n");
    ok = SD.rmdir(dir);
  }
  int len = snprintf(msg, sizeof(msg), "%s mode %c: %lu keys loaded in %lu ms, free heap %lu", ok ? "ok" : "FAILED",
                     mode, db ? (unsigned long)db->size() : 0, (unsigned long)(millis() - start),
                     (unsigned long)ESP.getFreeHeap());
  sendFrame('M', 0, (const uint8_t*)msg, len);
}

void processFrame(char type, uint8_t id, size_t len) {
  if (type == 'M' && len > 1) {  // mode followed by the unix time
    buffer[len < sizeof(buffer) ? len : sizeof(buffer) - 1] = 0;
    timeval now = {(time_t)atoll((const char*)buffer + 1), 0};
    settimeofday(&now, nullptr);
    return selectMode(buffer[0]);
  }
  if (type == 'S') {  // status
    char msg[100];
    int n = snprintf(msg, sizeof(msg), "free heap %lu, min free heap %lu, free stack %lu", (unsigned long)ESP.getFreeHeap(),
                     (unsigned long)ESP.getMinFreeHeap(), (unsigned long)uxTaskGetStackHighWaterMark(nullptr));
    return sendFrame('S', 0, (const uint8_t*)msg, n);
  }
  if (db == nullptr || id >= maxConnections) return;
  if (type == 'O') {  // open
    delete connections[id];
    prints[id].connection = id;
    connections[id] = new RedisConnection(*db, prints[id]);
    connections[id]->begin();
  } else if (type == 'C') {  // close
    delete connections[id];
    connections[id] = nullptr;
  } else if (type == 'D' && connections[id] != nullptr) {
    if (!connections[id]->receive(buffer, len)) {
      delete connections[id];
      connections[id] = nullptr;
      sendFrame('C', id, nullptr, 0);
    }
  }
}

void setup() {
  Serial.setRxBufferSize(8192);
  Serial.begin(460800);
  delay(200);
  sendFrame('R', 0, nullptr, 0);  // ready
}

void loop() {
  uint8_t header[5];
  if (Serial.available() > 0) {
    if (Serial.read() == 0x7E && Serial.readBytes(header + 1, 4) == 4) {
      size_t len = header[3] << 8 | header[4];
      if (len <= sizeof(buffer) && Serial.readBytes(buffer, len) == len) processFrame(header[1], header[2], len);
    }
  } else if (db != nullptr) {
    db->doLoop();
  }
}
