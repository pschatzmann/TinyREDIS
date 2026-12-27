#include "device_tests.h"
#define main testMain
namespace network_tests {
#include <../tests/test_network.cpp>
}
#undef main

int runNetworkTests() { return network_tests::testMain(); }
