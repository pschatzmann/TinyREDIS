#pragma once
#include <functional>
#include <list>
#include <map>
#include <new>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "RedisAllocator.h"
#include "RedisConfig.h"

/// All classes of the TinyREDIS library
namespace tinyredis {

/// Binary save string
using StoredString =
    std::basic_string<char, std::char_traits<char>, RedisAllocator<char>>;
/// Command with its arguments
using RedisArgs = std::vector<StoredString, RedisAllocator<StoredString>>;
using StoredList = std::list<StoredString, RedisAllocator<StoredString>>;
using StoredHash =
    std::map<StoredString, StoredString, std::less<StoredString>,
             RedisAllocator<std::pair<const StoredString, StoredString>>>;
using StoredSet = std::set<StoredString, std::less<StoredString>,
                          RedisAllocator<StoredString>>;

/**
 * @brief Sorted set: a vector which is sorted by score and member. This needs
 * much less memory than the skiplist + hashtable of the official server; the
 * lookup of a member is linear.
 * @ingroup redis_internal
 */
class StoredZSet {
 public:
  /// Member with its score
  struct Item {
    double score;
    StoredString member;
  };

  size_t size() const { return items.size(); }
  const Item& operator[](size_t idx) const { return items[idx]; }

  /// Provides the index of the member or -1
  int find(const StoredString& member) const {
    for (size_t j = 0; j < items.size(); j++) {
      if (items[j].member == member) return (int)j;
    }
    return -1;
  }

  /// Adds a member which must not exist yet
  void insert(double score, const StoredString& member) {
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
/// @ingroup redis_internal
class StoredValue {
 public:
  StoredValue() = default;
  explicit StoredValue(RedisType t) : type_(t) {
    switch (t) {
      case RedisType::String: ptr = create<StoredString>(); break;
      case RedisType::List: ptr = create<StoredList>(); break;
      case RedisType::Hash: ptr = create<StoredHash>(); break;
      case RedisType::Set: ptr = create<StoredSet>(); break;
      case RedisType::ZSet: ptr = create<StoredZSet>(); break;
      case RedisType::None: break;
    }
  }
  StoredValue(StoredValue&& other) { swap(other); }
  StoredValue& operator=(StoredValue&& other) {
    swap(other);
    return *this;
  }
  StoredValue(const StoredValue&) = delete;
  StoredValue& operator=(const StoredValue&) = delete;
  ~StoredValue() {
    if (ptr == nullptr) return;
    switch (type_) {
      case RedisType::String: destroy<StoredString>(); break;
      case RedisType::List: destroy<StoredList>(); break;
      case RedisType::Hash: destroy<StoredHash>(); break;
      case RedisType::Set: destroy<StoredSet>(); break;
      case RedisType::ZSet: destroy<StoredZSet>(); break;
      case RedisType::None: break;
    }
  }

  /// Value which is only available in the storage
  static StoredValue unloaded(RedisType type) {
    StoredValue result;
    result.type_ = type;
    return result;
  }

  bool isLoaded() const { return ptr != nullptr; }

  /// Releases the memory of a value which is available in the storage
  void unload() {
    StoredValue tmp;
    std::swap(tmp.ptr, ptr);
    tmp.type_ = type_;
  }

  /// Takes over the content of another value with the same type
  void setContent(StoredValue& other) { std::swap(ptr, other.ptr); }

  RedisType type() const { return type_; }
  StoredString& str() { return *static_cast<StoredString*>(ptr); }
  StoredList& list() { return *static_cast<StoredList*>(ptr); }
  StoredHash& hash() { return *static_cast<StoredHash*>(ptr); }
  StoredSet& set() { return *static_cast<StoredSet*>(ptr); }
  StoredZSet& zset() { return *static_cast<StoredZSet*>(ptr); }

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
  StoredValue clone() {
    StoredValue result(type_);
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

  void swap(StoredValue& other) {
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
/// @ingroup redis_internal
struct StoredKey {
  explicit StoredKey(const StoredString& key) : hash(hashOf(key)), name(key) {}
  /// Smallest possible key for the indicated hash
  explicit StoredKey(uint32_t h) : hash(h) {}

  bool operator<(const StoredKey& other) const {
    return hash != other.hash ? hash < other.hash : name < other.name;
  }

  /// FNV-1a: 0 is not used because it marks the start and end of a SCAN
  static uint32_t hashOf(const StoredString& key) {
    uint32_t h = 2166136261u;
    for (char c : key) h = (h ^ (uint8_t)c) * 16777619u;
    return h == 0 ? 1 : h;
  }

  uint32_t hash;
  StoredString name;
};

using RedisKeyspace =
    std::map<StoredKey, StoredValue, std::less<StoredKey>,
             RedisAllocator<std::pair<const StoredKey, StoredValue>>>;

}  // namespace tinyredis
