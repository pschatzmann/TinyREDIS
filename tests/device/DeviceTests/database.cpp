#include "device_tests.h"
#define main testMain
namespace database_tests {
#include <../tests/test_database.cpp>
}
#undef main

int runDatabaseTests() { return database_tests::testMain(); }
