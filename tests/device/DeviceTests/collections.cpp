#include "device_tests.h"
// no namespace: the test is adding a converter to the library
#define main testMain
#include <../tests/test_collections.cpp>
#undef main

int runCollectionTests() { return testMain(); }
