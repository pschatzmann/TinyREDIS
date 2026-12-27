#include "device_tests.h"
#define main testMain
namespace storage_tests {
#include <../tests/test_storage.cpp>
}
#undef main

int runStorageTests() { return storage_tests::testMain(); }
