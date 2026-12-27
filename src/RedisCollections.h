#pragma once
// Entry point for the collections which are inspired by the STL: the data is
// stored on the server
#include "RedisClient.h"
#include "redis/collections/RedisBitset.h"
#include "redis/collections/RedisDeque.h"
#include "redis/collections/RedisKey.h"
#include "redis/collections/RedisKeys.h"
#include "redis/collections/RedisMap.h"
#include "redis/collections/RedisPriorityQueue.h"
#include "redis/collections/RedisQueue.h"
#include "redis/collections/RedisRingBuffer.h"
#include "redis/collections/RedisSet.h"
#include "redis/collections/RedisSortedSet.h"
#include "redis/collections/RedisString.h"
#include "redis/collections/RedisTopic.h"
#include "redis/collections/RedisTransaction.h"
#include "redis/collections/RedisValue.h"
#include "redis/collections/RedisVector.h"
