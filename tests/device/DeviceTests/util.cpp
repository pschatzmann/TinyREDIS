#include "device_tests.h"
#define main testMain
namespace util_tests {
#include <../tests/test_util.cpp>
}
#undef main

int runUtilTests() { return util_tests::testMain(); }
