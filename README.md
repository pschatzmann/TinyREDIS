# TinyREDIS

[![Arduino Library](https://img.shields.io/badge/Arduino-Library-blue.svg)](https://www.arduino.cc/reference/en/libraries/)
[![CMake](https://img.shields.io/badge/CMake-Supported-blue.svg)](https://cmake.org/)
[![License: MIT](https://img.shields.io/badge/License-MIT-yellow.svg)](LICENSE)

There are two common problems when you work with microcontrollers:

- __RAM is very limited__: if your data does not fit, you can move it to the network and just load the values that you need at the moment.
- __Data needs to be shared__: sensor values, settings, commands or events must be available to other devices and programs. This usually means that you define your own protocol.

[Redis](https://redis.io) solves both of them: it is a simple and very popular key/value database which is accessed over the
network. The protocol is lightweight enough for a microcontroller and there are tools and client libraries for practically
all programming languages. The official server, however, needs an operating system and much more memory than a
microcontroller can offer.

This header only library closes the gap and provides

- a __server__ (`RedisServer`) which runs directly on your microcontroller: your PC, your phone or other microcontrollers can access the data with `redis-cli` or any Redis client library that supports the RESP2 protocol. No additional computer is needed.
- a __client__ (`RedisClient`) to store and exchange data with any Redis server: the official one on a PC or Raspberry Pi, or another microcontroller, e.g. with PSRAM or an SD card.

Beyond storing simple values you get lists, hashes, sets, sorted sets, keys which expire automatically, transactions and
messages with publish / subscribe.

The network is defined by the Arduino objects that you pass to the constructor (e.g. a `WiFiServer`, `EthernetServer`,
`WiFiClient` or `WiFiClientSecure`), so the library is not limited to a specific platform. The data is kept in memory (on
the ESP32 and RP2350 in the PSRAM, if available) and can optionally be stored in files, e.g. on an SD card.

## Documentation

The documentation is in the [Wiki](https://github.com/pschatzmann/TinyREDIS/wiki):

- [Tutorial](https://github.com/pschatzmann/TinyREDIS/wiki/Tutorial): introduction to Redis for Arduino users
- [Server](https://github.com/pschatzmann/TinyREDIS/wiki/Server): setup and access to the data from your own sketch
- [Storage](https://github.com/pschatzmann/TinyREDIS/wiki/Storage): storing the data on an SD card
- [Client](https://github.com/pschatzmann/TinyREDIS/wiki/Client): commands, publish / subscribe and pipelining
- [Supported Commands](https://github.com/pschatzmann/TinyREDIS/wiki/Supported-Commands)
- [STL Inspired Collection Classes](https://github.com/pschatzmann/TinyREDIS/wiki/STL-Inspired-Collection-Classes): use the data like the containers of the C++ standard library
- [Configuration](https://github.com/pschatzmann/TinyREDIS/wiki/Configuration): memory limits and other settings
- [Running on the Desktop](https://github.com/pschatzmann/TinyREDIS/wiki/Running-on-the-Desktop): build with cmake and automatic tests
- [Class Documentation](https://pschatzmann.github.io/TinyREDIS/annotated.html): generated with Doxygen

Examples

- [server](examples/server/server.ino): Redis server
- [server-local](examples/server-local/server-local.ino): the sketch provides its own sensor data
- [server-sd](examples/server-sd/server-sd.ino): the data is stored on an SD card
- [client](examples/client/client.ino): writes and reads values
- [client-subscribe](examples/client-subscribe/client-subscribe.ino): receives messages
- [collections](examples/collections/collections.ino): map, ring buffer and queue which are shared by multiple devices

## Installation

You can download the library as zip and call include Library -> zip library. Or you can git clone this project into the Arduino libraries folder e.g. with

```
cd  ~/Documents/Arduino/libraries
git clone https://github.com/pschatzmann/TinyREDIS.git
```

I recommend to use git because you can easily update to the latest version just by executing the ```git pull``` command in the project folder.

The library needs the C++ standard library, so AVR boards (Uno, Mega) are not supported.

## License

[MIT](LICENSE)
