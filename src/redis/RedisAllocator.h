#pragma once
#include <stddef.h>
#include <stdlib.h>

#include "RedisConfig.h"

namespace tinyredis {

/**
 * @brief STL allocator which uses the PSRAM of an ESP32 or RP2350 first. If
 * there is no PSRAM or if it is full we use the regular memory. On all other
 * platforms this is just the regular memory.
 * @ingroup redis_server
 */
template <typename T>
struct RedisPSRAMAllocator {
  using value_type = T;

  RedisPSRAMAllocator() = default;
  template <typename U>
  RedisPSRAMAllocator(const RedisPSRAMAllocator<U>&) {}

  T* allocate(size_t n) {
    void* result = allocatePSRAM(n * sizeof(T));
    if (result == nullptr) result = malloc(n * sizeof(T));
    // we can't throw: exceptions are usually disabled on microcontrollers
    if (result == nullptr) abort();
    return static_cast<T*>(result);
  }

  // free() supports both types of memory
  void deallocate(T* ptr, size_t) { free(ptr); }

 protected:
  /// @return nullptr if there is no PSRAM or not enough space
  static void* allocatePSRAM(size_t size) {
#if defined(ESP32)
    return ps_malloc(size);
#elif defined(RP2350_PSRAM_CS)
    return pmalloc(size);
#else
    (void)size;
    return nullptr;
#endif
  }
};

template <typename T, typename U>
bool operator==(const RedisPSRAMAllocator<T>&, const RedisPSRAMAllocator<U>&) {
  return true;
}
template <typename T, typename U>
bool operator!=(const RedisPSRAMAllocator<T>&, const RedisPSRAMAllocator<U>&) {
  return false;
}

/// Number of bytes which are allocated by the databases (all instances)
inline size_t& redisUsedMemory() {
  static size_t used = 0;
  return used;
}

/**
 * @brief STL allocator of the database: it keeps track of the memory which is
 * allocated with the REDIS_ALLOCATOR. This gives us the used_memory of INFO and
 * allows to enforce maxmemory.
 * @ingroup redis_internal
 */
template <typename T>
struct RedisAllocator {
  using value_type = T;
  /// estimated heap management overhead per allocation
  static constexpr size_t kOverhead = 8;

  RedisAllocator() = default;
  template <typename U>
  RedisAllocator(const RedisAllocator<U>&) {}

  T* allocate(size_t n) {
    T* result = REDIS_ALLOCATOR<T>().allocate(n);
    redisUsedMemory() += n * sizeof(T) + kOverhead;
    return result;
  }

  void deallocate(T* ptr, size_t n) {
    redisUsedMemory() -= n * sizeof(T) + kOverhead;
    REDIS_ALLOCATOR<T>().deallocate(ptr, n);
  }
};

template <typename T, typename U>
bool operator==(const RedisAllocator<T>&, const RedisAllocator<U>&) {
  return true;
}
template <typename T, typename U>
bool operator!=(const RedisAllocator<T>&, const RedisAllocator<U>&) {
  return false;
}

}  // namespace tinyredis
