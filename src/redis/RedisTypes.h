#pragma once
#include <functional>
#include <list>
#include <map>
#include <new>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "RedisConfig.h"

/// All classes of the TinyREDIS library
namespace tinyredis {

/// Number of bytes which are allocated by the databases (all instances)
inline size_t& redisUsedMemory() {
  static size_t used = 0;
  return used;
}

/**
 * @brief STL allocator which keeps track of the used memory: this gives us the
 * used_memory of INFO and allows to enforce maxmemory.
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
    void* result = REDIS_MALLOC(n * sizeof(T));
    // we can't throw: exceptions are usually disabled on microcontrollers
    if (result == nullptr) abort();
    redisUsedMemory() += n * sizeof(T) + kOverhead;
    return static_cast<T*>(result);
  }

  void deallocate(T* ptr, size_t n) {
    redisUsedMemory() -= n * sizeof(T) + kOverhead;
    REDIS_FREE(ptr);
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

/// Binary save string
using RedisString =
    std::basic_string<char, std::char_traits<char>, RedisAllocator<char>>;
/// Command with its arguments
using RedisArgs = std::vector<RedisString, RedisAllocator<RedisString>>;
using RedisList = std::list<RedisString, RedisAllocator<RedisString>>;
using RedisHash =
    std::map<RedisString, RedisString, std::less<RedisString>,
             RedisAllocator<std::pair<const RedisString, RedisString>>>;
using RedisSet = std::set<RedisString, std::less<RedisString>,
                          RedisAllocator<RedisString>>;

/**
 * @brief Sorted set: a vector which is sorted by score and member. This needs
 * much less memory than the skiplist + hashtable of the official server; the
 * lookup of a member is linear.
 */
class RedisZSet {
 public:
  /// Member with its score
  struct Item {
    double score;
    RedisString member;
  };

  size_t size() const { return items.size(); }
  const Item& operator[](size_t idx) const { return items[idx]; }

  /// Provides the index of the member or -1
  int find(const RedisString& member) const {
    for (size_t j = 0; j < items.size(); j++) {
      if (items[j].member == member) return (int)j;
    }
    return -1;
  }

  /// Adds a member which must not exist yet
  void insert(double score, const RedisString& member) {
    size_t lo = 0, hi = items.size();
    while (lo < hi) {
      size_t mid = (lo + hi) / 2;
      const Item& it = items[mid];
      if (it.score < score || (it.score == score && it.member < member)) {
        lo = mid + 1;
      } else {
        hi = mid;
      }
    }
    items.insert(items.begin() + lo, Item{score, member});
  }

  /// Removes the items from (inclusive) - to (exclusive)
  void erase(size_t from, size_t to) {
    items.erase(items.begin() + from, items.begin() + to);
  }

  /// Index of the first item with a score >= limit (or > limit if after)
  size_t lowerBound(double limit, bool after) const {
    size_t lo = 0, hi = items.size();
    while (lo < hi) {
      size_t mid = (lo + hi) / 2;
      double s = items[mid].score;
      if (s < limit || (after && s == limit)) {
        lo = mid + 1;
      } else {
        hi = mid;
      }
    }
    return lo;
  }

 protected:
  std::vector<Item, RedisAllocator<Item>> items;
};

enum class RedisType : uint8_t { None, String, List, Hash, Set, ZSet };

/// Value of a key with its (optional) expiration time
class RedisValue {
 public:
  RedisValue() = default;
  explicit RedisValue(RedisType t) : type_(t) {
    switch (t) {
      case RedisType::String: ptr = create<RedisString>(); break;
      case RedisType::List: ptr = create<RedisList>(); break;
      case RedisType::Hash: ptr = create<RedisHash>(); break;
      case RedisType::Set: ptr = create<RedisSet>(); break;
      case RedisType::ZSet: ptr = create<RedisZSet>(); break;
      case RedisType::None: break;
    }
  }
  RedisValue(RedisValue&& other) { swap(other); }
  RedisValue& operator=(RedisValue&& other) {
    swap(other);
    return *this;
  }
  RedisValue(const RedisValue&) = delete;
  RedisValue& operator=(const RedisValue&) = delete;
  ~RedisValue() {
    if (ptr == nullptr) return;
    switch (type_) {
      case RedisType::String: destroy<RedisString>(); break;
      case RedisType::List: destroy<RedisList>(); break;
      case RedisType::Hash: destroy<RedisHash>(); break;
      case RedisType::Set: destroy<RedisSet>(); break;
      case RedisType::ZSet: destroy<RedisZSet>(); break;
      case RedisType::None: break;
    }
  }

  /// Value which is only available in the storage
  static RedisValue unloaded(RedisType type) {
    RedisValue result;
    result.type_ = type;
    return result;
  }

  bool isLoaded() const { return ptr != nullptr; }

  /// Releases the memory of a value which is available in the storage
  void unload() {
    RedisValue tmp;
    std::swap(tmp.ptr, ptr);
    tmp.type_ = type_;
  }

  /// Takes over the content of another value with the same type
  void setContent(RedisValue& other) { std::swap(ptr, other.ptr); }

  RedisType type() const { return type_; }
  RedisString& str() { return *static_cast<RedisString*>(ptr); }
  RedisList& list() { return *static_cast<RedisList*>(ptr); }
  RedisHash& hash() { return *static_cast<RedisHash*>(ptr); }
  RedisSet& set() { return *static_cast<RedisSet*>(ptr); }
  RedisZSet& zset() { return *static_cast<RedisZSet*>(ptr); }

  /// Collections without any entries must be removed from the database
  bool isEmptyCollection() {
    if (!isLoaded()) return false;
    switch (type_) {
      case RedisType::List: return list().empty();
      case RedisType::Hash: return hash().empty();
      case RedisType::Set: return set().empty();
      case RedisType::ZSet: return zset().size() == 0;
      default: return false;
    }
  }

  /// Provides a deep copy
  RedisValue clone() {
    RedisValue result(type_);
    result.expires = expires;
    switch (type_) {
      case RedisType::String: result.str() = str(); break;
      case RedisType::List: result.list() = list(); break;
      case RedisType::Hash: result.hash() = hash(); break;
      case RedisType::Set: result.set() = set(); break;
      case RedisType::ZSet: result.zset() = zset(); break;
      case RedisType::None: break;
    }
    return result;
  }

  /// Expiration time in ms of the internal clock: 0 = never
  uint64_t expires = 0;

  // The following belong to the entry in the keyspace: they stay the same if a
  // new value is assigned

  /// Identifies the value in the storage: 0 = not stored
  uint16_t storageId = 0;
  /// Is used to remove the least recently used values from the RAM
  uint32_t lastUsed = 0;

 protected:
  RedisType type_ = RedisType::None;
  void* ptr = nullptr;

  void swap(RedisValue& other) {
    std::swap(expires, other.expires);
    std::swap(type_, other.type_);
    std::swap(ptr, other.ptr);
  }
  template <typename T>
  static void* create() {
    return new (RedisAllocator<T>().allocate(1)) T();
  }
  template <typename T>
  void destroy() {
    T* obj = static_cast<T*>(ptr);
    obj->~T();
    RedisAllocator<T>().deallocate(obj, 1);
  }
};

/// Key with its hash. The keys are sorted by hash, so that the hash can be used
/// as cursor by SCAN: it stays valid when keys are added or deleted
struct RedisKey {
  explicit RedisKey(const RedisString& key) : hash(hashOf(key)), name(key) {}
  /// Smallest possible key for the indicated hash
  explicit RedisKey(uint32_t h) : hash(h) {}

  bool operator<(const RedisKey& other) const {
    return hash != other.hash ? hash < other.hash : name < other.name;
  }

  /// FNV-1a: 0 is not used because it marks the start and end of a SCAN
  static uint32_t hashOf(const RedisString& key) {
    uint32_t h = 2166136261u;
    for (char c : key) h = (h ^ (uint8_t)c) * 16777619u;
    return h == 0 ? 1 : h;
  }

  uint32_t hash;
  RedisString name;
};

using RedisKeyspace =
    std::map<RedisKey, RedisValue, std::less<RedisKey>,
             RedisAllocator<std::pair<const RedisKey, RedisValue>>>;

}  // namespace tinyredis
