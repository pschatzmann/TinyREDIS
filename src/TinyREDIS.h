#pragma once
// Entry point for the Redis client and server functionality
#include "RedisClient.h"
#include "RedisServer.h"
#include "redis/RedisLocalConnection.h"

/**
 * @defgroup redis_server Server
 * @brief Provides the database: in the network or just for your own sketch
 */

/**
 * @defgroup redis_storage Storage
 * @brief Stores the data of the server permanently: for example on an SD card
 */

/**
 * @defgroup redis_client Client
 * @brief Access to any Redis server with the help of commands
 */

/**
 * @defgroup redis_collections STL Inspired Collection Classes
 * @brief Use the data of a server like the containers of the C++ standard library
 */

/**
 * @defgroup redis_internal Internal Classes
 * @brief Implementation of the server: not needed in your sketch
 */
