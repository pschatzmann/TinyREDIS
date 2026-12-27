/**
 * Runs the desktop tests on an ESP32 with PSRAM: the result is reported on
 * Serial. No WiFi network is needed because the server and the clients are both
 * running on the device. The storage is tested with a real SD card: we use a
 * new directory which is deleted at the end.
 */
#include "device_tests.h"
#include "esp_pthread.h"
#include <sys/time.h>

// SD pins of the AI Thinker AudioKit
const int sdClk = 14, sdMiso = 2, sdMosi = 15, sdCs = 13;

// the tests are using much more stack than the library
SET_LOOP_TASK_STACK_SIZE(32 * 1024);

void run(const char* name, int (*tests)()) {
  Serial.printf("=== %s\n", name);
  uint32_t start = millis();
  int rc = tests();
  Serial.printf("=== %s: %s (%lu ms, free heap %lu, min free heap %lu)\n", name, rc == 0 ? "ok" : "FAILED",
                (unsigned long)(millis() - start), (unsigned long)ESP.getFreeHeap(),
                (unsigned long)ESP.getMinFreeHeap());
}

void setup() {
  Serial.begin(115200);
  delay(500);
  Serial.printf("\n%s rev %d, free heap %lu, PSRAM %lu\n", ESP.getChipModel(), ESP.getChipRevision(),
                (unsigned long)ESP.getFreeHeap(), (unsigned long)ESP.getPsramSize());

  // the clock is needed for EXPIREAT and for the expiration after a restart
  timeval now = {1800000000, 0};
  settimeofday(&now, nullptr);

  SPI.begin(sdClk, sdMiso, sdMosi, sdCs);
  bool hasSD = SD.begin(sdCs, SPI);
  Serial.printf("SD card: %s, type %d, %lu MB\n", hasSD ? "ok" : "NOT AVAILABLE", (int)SD.cardType(),
                (unsigned long)(SD.cardSize() >> 20));

  // the server runs in a std::thread with the priority of the loop task
  auto cfg = esp_pthread_get_default_config();
  cfg.stack_size = 8192;
  cfg.prio = 1;
  cfg.pin_to_core = 1;
  esp_pthread_set_cfg(&cfg);
  // starts the network without connecting to anything
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);  // power save slows down the network

  run("util", runUtilTests);
  run("database", runDatabaseTests);
  run("storage", runStorageTests);
  run("server", runServerTests);
  run("network", runNetworkTests);
  run("collections", runCollectionTests);
  Serial.println("=== end of tests");
}

void loop() { delay(1000); }
