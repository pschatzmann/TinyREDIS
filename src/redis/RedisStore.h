#pragma once
#include "RedisSession.h"
#include "RedisStorage.h"

// Platforms which provide the actual time with gettimeofday()
#if REDIS_DESKTOP || defined(ESP32) || defined(ESP8266)
#define REDIS_HAS_CLOCK 1
#include <sys/time.h>
#else
#define REDIS_HAS_CLOCK 0
#endif

namespace tinyredis {

/// Error messages of the official server
namespace errors {
constexpr const char* kWrongType =
    "WRONGTYPE Operation against a key holding the wrong kind of value";
constexpr const char* kSyntax = "ERR syntax error";
constexpr const char* kNotInt =
    "ERR value is not an integer or out of range";
constexpr const char* kNotFloat = "ERR value is not a valid float";
constexpr const char* kNotSaved =
    "MISCONF The changes could not be written to the storage";
constexpr const char* kNoKey = "ERR no such key";
constexpr const char* kTooBig =
    "ERR string exceeds maximum allowed size (proto-max-bulk-len)";
constexpr const char* kNaN =
    "ERR increment would produce NaN or Infinity";
constexpr const char* kNotPositive =
    "ERR value is out of range, must be positive";
}  // namespace errors

/**
 * @brief Keys and values with their expiration and the functions which are
 * shared by all commands.
 * @ingroup redis_internal
 */
class RedisStore {
 public:
  RedisStore() = default;
  RedisStore(const RedisStore&) = delete;
  RedisStore& operator=(const RedisStore&) = delete;

 protected:
  /// Command which is being processed
  struct Context {
    RedisSession& session;
    RedisArgs& a;
    RespWriter& out;
  };

  RedisKeyspace keys;
  RedisSession* sessions = nullptr;
  StoredString password;
  size_t maxMemory = REDIS_MAX_MEMORY;
  uint64_t now = 1;  // time in ms when the command was started
  uint32_t lastMillis = 0;
  uint32_t millisOverflows = 0;
  uint64_t epochOffset = 0;
  bool hasEpoch = false;
  uint64_t lastSweep = 0;
  uint32_t sweepPosition = 0;
  uint32_t lastId = 0;
  uint32_t totalConnections = 0;
  uint32_t totalCommands = 0;
  uint32_t expiredKeys = 0;

  RedisStorage* storage = nullptr;
  bool storageReady = false;
  bool isCached = true;
  uint32_t writeDelay = 0;
  uint32_t useCounter = 0;
  /// changed or deleted keys which must be saved, with their storageId
  std::map<StoredString, uint16_t, std::less<StoredString>,
           RedisAllocator<std::pair<const StoredString, uint16_t>>>
      unsaved;
  uint64_t unsavedSince = 0;
  uint64_t lastSaveAttempt = 0;
  bool saveFailed = false;

  // ---------------------------------------------------------------- Time

  /// 64 bit version of millis() which starts with 1
  uint64_t clock() {
    uint32_t ms = millis();
    if (ms < lastMillis) millisOverflows++;
    lastMillis = ms;
    return (((uint64_t)millisOverflows) << 32) + ms + 1;
  }

  void updateTime() { now = clock(); }

  /// Provides the unix time in ms - or 0 if it is not known
  uint64_t unixTime() {
    if (hasEpoch) return now + epochOffset;
#if REDIS_HAS_CLOCK
    timeval tv;
    gettimeofday(&tv, nullptr);
    // before 2001: the time has not been set up yet
    if (tv.tv_sec > 1000000000) {
      return (uint64_t)tv.tv_sec * 1000 + tv.tv_usec / 1000;
    }
#endif
    return 0;
  }

  // ---------------------------------------------------------------- Keys

  bool isExpired(const StoredValue& v) const {
    return v.expires != 0 && v.expires <= now;
  }

  bool isMemoryFull() const {
    return maxMemory > 0 && redisUsedMemory() > maxMemory;
  }

  /// Must be called for all changes, so that WATCH and the storage are working.
  /// If a key is deleted it must be called before.
  void keyChanged(const StoredString& key) {
    if (storage != nullptr) {
      if (unsaved.empty()) unsavedSince = now;
      uint16_t& id = unsaved[key];
      auto it = keys.find(StoredKey(key));
      if (it != keys.end() && it->second.storageId != 0) {
        id = it->second.storageId;
      }
    }
    for (RedisSession* s = sessions; s != nullptr; s = s->next) {
      if (!s->watched.empty() && s->watched.count(key) > 0) {
        s->watchChanged = true;
      }
    }
  }

  /// Provides the value or nullptr
  StoredValue* find(const StoredString& key) {
    auto it = keys.find(StoredKey(key));
    if (it == keys.end()) return nullptr;
    if (isExpired(it->second)) {
      keyChanged(key);
      keys.erase(it);
      expiredKeys++;
      return nullptr;
    }
    return &it->second;
  }

  /// Provides the value (or nullptr) if it has the correct type: otherwise we
  /// report an error and return false
  bool find(Context& c, const StoredString& key, RedisType type,
            StoredValue*& value) {
    value = find(key);
    if (value != nullptr && value->type() != type) {
      c.out.error(errors::kWrongType);
      return false;
    }
    return true;
  }

  /// Creates or replaces the value
  StoredValue& create(const StoredString& key, RedisType type) {
    StoredValue& result = keys[StoredKey(key)];
    result = StoredValue(type);
    return result;
  }

  bool remove(const StoredString& key) {
    if (find(key) == nullptr) return false;
    // key might be a reference to the name of the entry
    keyChanged(key);
    keys.erase(StoredKey(key));
    return true;
  }

  /// Must be called after a value has been updated
  void updated(const StoredString& key, StoredValue& value) {
    keyChanged(key);
    if (value.isEmptyCollection()) keys.erase(StoredKey(key));
  }

  // ------------------------------------------------------------- Storage

  /// Makes sure that the value is in RAM
  bool load(const StoredKey& key, StoredValue& value) {
    return value.isLoaded() || storage->load(key, value);
  }

  /// Saves all changes. @return false if this was not possible: the changes
  /// stay in RAM and we try it again later.
  bool saveChanges() {
    lastSaveAttempt = now;
    saveFailed = false;
    for (auto it = unsaved.begin(); it != unsaved.end();) {
      if (saveChange(it->first, it->second)) {
        it = unsaved.erase(it);
      } else {
        saveFailed = true;
        ++it;
      }
    }
    return !saveFailed;
  }

  bool saveChange(const StoredString& name, uint16_t id) {
    auto it = keys.find(StoredKey(name));
    if (it == keys.end()) {
      return id == 0 || storage->remove(StoredKey(name), id);
    }
    StoredValue& value = it->second;
    // the key was deleted and created again
    if (value.storageId == 0) value.storageId = id;
    // e.g. only the expiration has been changed
    if (!load(it->first, value)) return false;
    uint64_t remaining = 0, unixExpires = 0;
    if (value.expires != 0) {
      remaining = value.expires > now ? value.expires - now : 1;
      uint64_t time = unixTime();
      if (time != 0) unixExpires = time + remaining;
    }
    if (!storage->save(it->first, value, unixExpires, remaining)) return false;
    if (!isCached) value.unload();
    return true;
  }

  /// Adds a key which was found in the storage
  void addStored(const RedisRecord& record) {
    StoredValue& value = keys[StoredKey(record.key)];
    value = StoredValue::unloaded(record.type);
    value.storageId = record.id;
    if (record.remaining == 0) return;
    value.expires = now + record.remaining;
    uint64_t time = unixTime();
    if (record.unixExpires != 0 && time != 0) {
      value.expires =
          record.unixExpires > time ? now + record.unixExpires - time : now;
    }
  }

  bool isUnloadable(const RedisKeyspace::value_type& entry) const {
    return entry.second.isLoaded() && unsaved.count(entry.first.name) == 0;
  }

  /// Removes the least recently used values from the RAM if we exceed the
  /// memory limit
  void freeMemory() {
    if (storage == nullptr || !isMemoryFull()) return;
    if (!unsaved.empty() && !saveFailed) saveChanges();
    // free a bit more, so that we do not need to do this for each command
    size_t target = maxMemory - maxMemory / 8;
    while (redisUsedMemory() > target) {
      bool found = false;
      uint32_t maxAge = 0;
      for (auto& entry : keys) {
        if (!isUnloadable(entry)) continue;
        found = true;
        uint32_t age = useCounter - entry.second.lastUsed;
        if (age > maxAge) maxAge = age;
      }
      if (!found) return;
      for (auto& entry : keys) {
        if (useCounter - entry.second.lastUsed >= maxAge - maxAge / 2 &&
            isUnloadable(entry)) {
          entry.second.unload();
          if (redisUsedMemory() <= target) return;
        }
      }
    }
  }

  // ----------------------------------------------------------- Arguments

  static bool is(const StoredString& a, const char* text) {
    return RedisUtil::equals(a, text);
  }

  static bool toInt(const StoredString& a, int64_t& value) {
    return RedisUtil::parseInt(a.data(), a.size(), value);
  }

  static bool toDouble(const StoredString& a, double& value) {
    return RedisUtil::parseDouble(a.c_str(), a.size(), value);
  }

  bool argInt(Context& c, const StoredString& a, int64_t& value,
              const char* error = errors::kNotInt) {
    if (toInt(a, value)) return true;
    c.out.error(error);
    return false;
  }

  bool argDouble(Context& c, const StoredString& a, double& value,
                 const char* error = errors::kNotFloat) {
    if (toDouble(a, value)) return true;
    c.out.error(error);
    return false;
  }

  /// Positive count
  bool argCount(Context& c, const StoredString& a, int64_t& value) {
    if (toInt(a, value) && value >= 0) return true;
    c.out.error(errors::kNotPositive);
    return false;
  }

  static StoredString fromInt(int64_t value) {
    char tmp[RedisUtil::kNumberSize];
    size_t len = RedisUtil::formatInt(value, tmp);
    return StoredString(tmp, len);
  }

  static bool addOverflows(int64_t a, int64_t b) {
    return (b > 0 && a > INT64_MAX - b) || (b < 0 && a < INT64_MIN - b);
  }

  static StoredString lower(const char* text) {
    StoredString result(text);
    for (char& ch : result) ch = (char)tolower((unsigned char)ch);
    return result;
  }

  static StoredString wrongArgs(const char* name) {
    StoredString error("ERR wrong number of arguments for '");
    error += name;
    error += "' command";
    return error;
  }

  static StoredString unknownCommand(const RedisArgs& a) {
    StoredString error("ERR unknown command '");
    error.append(a[0], 0, 128);
    error += "'";
    if (a.size() == 1) return error;
    error += ", with args beginning with: ";
    size_t start = error.size();
    for (size_t j = 1; j < a.size() && error.size() - start < 128; j++) {
      error += '\'';
      error.append(a[j], 0, 128 - (error.size() - start));
      error += "' ";
    }
    return error;
  }

  void unknownSubcommand(Context& c, const char* command) {
    StoredString error("ERR unknown subcommand '");
    error.append(c.a[1], 0, 128);
    error += "'. Try ";
    error += command;
    error += " HELP.";
    c.out.error(error);
  }

  static uint32_t randomNumber(size_t limit) {
    return (uint32_t)random((long)limit);
  }

  template <typename Collection>
  void writeAll(Context& c, const Collection& values) {
    c.out.array(values.size());
    for (const StoredString& value : values) c.out.bulk(value);
  }
};

}  // namespace tinyredis
