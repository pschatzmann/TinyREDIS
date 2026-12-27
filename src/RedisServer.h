#pragma once
// Entry point for the Redis database and server functionality
#include "redis/RedisServer.h"
#include "redis/RedisFileStorage.h"

#ifndef REDIS_USE_NAMESPACE
#define REDIS_USE_NAMESPACE true
#endif

#if REDIS_USE_NAMESPACE
using namespace tinyredis;
#endif
