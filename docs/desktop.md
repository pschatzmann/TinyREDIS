# Running on the Desktop

Examples and tests use the [Arduino Emulator](https://github.com/pschatzmann/Arduino-Emulator):

```
mkdir build && cd build
cmake ..
make
ctest --output-on-failure -j4
./examples/server
```

The server example uses the port 6379, so stop any other Redis server on your machine first.

| Option | |
|---|---|
| `-DFETCHCONTENT_SOURCE_DIR_ARDUINO_EMULATOR=<path>` | Use a local copy of the Arduino Emulator |
| `-DTINYREDIS_BUILD_TESTS=OFF`, `-DTINYREDIS_BUILD_EXAMPLES=OFF` | Do not build the tests or examples |
| `-DTINYREDIS_SANITIZE=OFF` | Run the tests without the address and undefined behavior sanitizer |
| `-DTINYREDIS_INTEROP=ON` | Include the comparison with the official server in ctest |

In your own cmake project you can add this directory with `add_subdirectory()` and link the target `tinyredis`.

## Tests

All database tests are executed with the data in memory, in files with cache and in files only.

The tests can also compare the replies with the ones of the official Redis server, which needs docker:

```
docker pull redis:8-alpine
tests/interop/run_interop.sh build/tests
```
