# Automatic tests which run on the desktop: each file is a separate executable,
# so that they can be executed in parallel with ctest -j
find_package(Threads REQUIRED)

option(TINYREDIS_SANITIZE "Run the tests with the address and undefined behavior sanitizer" ON)

foreach(name util database storage server network collections)
  add_executable(redis-test-${name} test_${name}.cpp)
  target_link_libraries(redis-test-${name} PRIVATE arduino_emulator tinyredis Threads::Threads)
  target_compile_definitions(redis-test-${name} PRIVATE USE_FILESYSTEM)
  target_compile_features(redis-test-${name} PRIVATE cxx_std_17)
  target_compile_options(redis-test-${name} PRIVATE -Wall -Wextra -Wno-unused-parameter -g -O1)
  if(TINYREDIS_SANITIZE)
    target_compile_options(redis-test-${name} PRIVATE -fsanitize=address,undefined)
    target_link_options(redis-test-${name} PRIVATE -fsanitize=address,undefined)
  endif()
  add_test(NAME redis-${name} COMMAND redis-test-${name})
  set_tests_properties(redis-${name} PROPERTIES TIMEOUT 120)
endforeach()

# Server and client for the comparison with the official server
add_executable(redis-interop-server interop/interop_server.cpp)
target_link_libraries(redis-interop-server PRIVATE arduino_emulator tinyredis)
target_compile_definitions(redis-interop-server PRIVATE USE_FILESYSTEM)
add_executable(redis-interop-client interop/interop_client.cpp)
target_link_libraries(redis-interop-client PRIVATE arduino_emulator tinyredis Threads::Threads)

# the tests of the collections with a server in the network
add_executable(redis-interop-collections test_collections.cpp)
target_compile_definitions(redis-interop-collections PRIVATE REDIS_TEST_NETWORK)
target_link_libraries(redis-interop-collections PRIVATE arduino_emulator tinyredis)

option(TINYREDIS_INTEROP "Compare with the official Redis server (needs docker and python3)" OFF)
if(TINYREDIS_INTEROP)
  add_test(NAME redis-interop COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/interop/run_interop.sh ${CMAKE_CURRENT_BINARY_DIR})
endif()
