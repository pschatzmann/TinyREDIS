#pragma once
/**
 * @file RedisConfig.h
 * @brief All compile time settings. Each of them can be overwritten by
 * defining it before including the library (or with a compiler flag).
 */
#include <Arduino.h>
#include <Client.h>
#include <IPAddress.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

// Desktop build with the Arduino-Emulator
#if defined(IS_DESKTOP) || defined(ARDUINO_EMULATOR_LINUX)
#define REDIS_DESKTOP 1
#else
#define REDIS_DESKTOP 0
#endif

/// Version of this library
#define TINYREDIS_VERSION "0.1.0"

/// Redis version which is reported to the clients
#ifndef REDIS_COMPATIBLE_VERSION
#define REDIS_COMPATIBLE_VERSION "7.0.0"
#endif

/// Default Redis port
#ifndef REDIS_PORT
#define REDIS_PORT 6379
#endif

/// Max number of clients which can be connected to the server at the same time
#ifndef REDIS_MAX_CLIENTS
#define REDIS_MAX_CLIENTS (REDIS_DESKTOP ? 32 : 4)
#endif

/// Max number of arguments of a single command
#ifndef REDIS_MAX_ARGS
#define REDIS_MAX_ARGS (REDIS_DESKTOP ? 65536 : 256)
#endif

/// Max size in bytes of a single key or value
#ifndef REDIS_MAX_BULK
#define REDIS_MAX_BULK (REDIS_DESKTOP ? 16777216 : 8192)
#endif

/// Max size in bytes of all arguments of a command
#ifndef REDIS_MAX_REQUEST
#define REDIS_MAX_REQUEST (2 * (REDIS_MAX_BULK))
#endif

/// Max size in bytes of a reply which is accepted by the RedisClient
#ifndef REDIS_MAX_REPLY
#define REDIS_MAX_REPLY (REDIS_DESKTOP ? 268435456 : 32768)
#endif

/// Default for the maxmemory setting in bytes (0 = unlimited)
#ifndef REDIS_MAX_MEMORY
#if REDIS_DESKTOP
#define REDIS_MAX_MEMORY 0
#elif defined(ESP32) || defined(ARDUINO_ARCH_RP2040)
#define REDIS_MAX_MEMORY 98304
#elif defined(ESP8266)
#define REDIS_MAX_MEMORY 16384
#else
#define REDIS_MAX_MEMORY 8192
#endif
#endif

/// Size of the read and write buffers of each connection
#ifndef REDIS_IO_BUFFER
#define REDIS_IO_BUFFER (REDIS_DESKTOP ? 4096 : 256)
#endif

/// Time in ms the client waits for a reply
#ifndef REDIS_TIMEOUT
#define REDIS_TIMEOUT 5000
#endif

/// Time in ms after which a peer that does not accept any data is given up
#ifndef REDIS_WRITE_TIMEOUT
#define REDIS_WRITE_TIMEOUT 2000
#endif

/// The server closes connections which are idle for this time in ms (0 = never)
#ifndef REDIS_IDLE_TIMEOUT
#define REDIS_IDLE_TIMEOUT (REDIS_DESKTOP ? 0 : 300000)
#endif

/// Time in ms which RedisServer::doLoop() waits when there was nothing to do.
/// On the ESP32 a loop that never waits can block all other tasks which use the
/// network on the same core
#ifndef REDIS_IDLE_DELAY
#if defined(ESP32)
#define REDIS_IDLE_DELAY 1
#else
#define REDIS_IDLE_DELAY 0
#endif
#endif

/// Memory allocation of the database: e.g. define REDIS_MALLOC as ps_malloc to
/// store the data in the PSRAM of an ESP32
#ifndef REDIS_MALLOC
#define REDIS_MALLOC malloc
#endif
#ifndef REDIS_FREE
#define REDIS_FREE free
#endif
