#include "device_tests.h"
#define main testMain
namespace server_tests {
#include <../tests/test_server.cpp>
}
#undef main

int runServerTests() { return server_tests::testMain(); }
