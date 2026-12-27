#pragma once
// Everything which is used by the desktop tests must be included here, because
// each test file is included in its own namespace
#include <Arduino.h>
#include <SD.h>
#include <SPI.h>
#include <WiFi.h>
#include <stdio.h>

#include <algorithm>
#include <atomic>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <numeric>
#include <set>
#include <string>
#include <thread>
#include <vector>

// the desktop is executing 200000 random commands
#define TEST_FUZZ_COUNT 20000

#include "RedisCollections.h"
#include "TinyREDIS.h"

int runUtilTests();
int runDatabaseTests();
int runStorageTests();
int runServerTests();
int runNetworkTests();
int runCollectionTests();
