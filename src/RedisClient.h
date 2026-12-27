#pragma once
// Entry point for the Redis client functionality
#include "redis/RedisClient.h"

#ifndef REDIS_USE_NAMESPACE
#define REDIS_USE_NAMESPACE true
#endif

#if REDIS_USE_NAMESPACE
using namespace tinyredis;
#endif
