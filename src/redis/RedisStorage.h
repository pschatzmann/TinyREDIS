#pragma once
#include "RedisTypes.h"

namespace tinyredis {

/// Description of a stored value
/// @ingroup redis_storage
struct RedisRecord {
  StoredString key;
  RedisType type = RedisType::None;
  /// Identifies the stored value in the storage: 0 = not stored
  uint16_t id = 0;
  /// Expiration as unix time in ms: 0 = never or the time was not known
  uint64_t unixExpires = 0;
  /// Time in ms until the expiration when the record was saved: 0 = never
  uint64_t remaining = 0;
  /// Internal: version, size and checksum of the value
  uint32_t sequence = 0;
  uint32_t size = 0;
  uint32_t crc = 0;
};

/**
 * @brief Interface for the permanent storage of a RedisDatabase. The database
 * keeps the keys in RAM and loads the values on request.
 * @ingroup redis_storage
 */
class RedisStorage {
 public:
  using Callback = std::function<void(const RedisRecord&)>;

  virtual ~RedisStorage() = default;
  /// Reports all stored records. If a key is reported more than once, the last
  /// one is valid
  virtual bool begin(Callback callback) = 0;
  /// Reads the value: value.storageId defines the record
  virtual bool load(const StoredKey& key, StoredValue& value) = 0;
  /// Writes the value and updates value.storageId
  virtual bool save(const StoredKey& key, StoredValue& value,
                    uint64_t unixExpires, uint64_t remaining) = 0;
  /// Deletes the value: it is no error if it does not exist
  virtual bool remove(const StoredKey& key, uint16_t id) = 0;
};

/// Converts values to a sequence of bytes and back
/// @ingroup redis_storage
struct RedisSerializer {
  static uint32_t crc32(uint32_t crc, const uint8_t* data, size_t len) {
    crc = ~crc;
    for (size_t j = 0; j < len; j++) {
      crc ^= data[j];
      for (int bit = 0; bit < 8; bit++) {
        crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1)));
      }
    }
    return ~crc;
  }

  static void put(uint8_t* out, uint64_t value, int bytes) {
    for (int j = 0; j < bytes; j++) out[j] = (uint8_t)(value >> (8 * j));
  }

  static uint64_t get(const uint8_t* in, int bytes) {
    uint64_t result = 0;
    for (int j = 0; j < bytes; j++) result |= (uint64_t)in[j] << (8 * j);
    return result;
  }

  /// @tparam Sink provides write(const uint8_t*, size_t)
  template <typename Sink>
  static void write(Sink& out, StoredValue& value) {
    switch (value.type()) {
      case RedisType::String:
        out.write((const uint8_t*)value.str().data(), value.str().size());
        break;
      case RedisType::List:
        for (auto& item : value.list()) writeText(out, item);
        break;
      case RedisType::Hash:
        for (auto& item : value.hash()) {
          writeText(out, item.first);
          writeText(out, item.second);
        }
        break;
      case RedisType::Set:
        for (auto& item : value.set()) writeText(out, item);
        break;
      case RedisType::ZSet:
        for (size_t j = 0; j < value.zset().size(); j++) {
          const StoredZSet::Item& item = value.zset()[j];
          uint64_t bits;
          static_assert(sizeof(bits) == sizeof(item.score), "64 bit double");
          memcpy(&bits, &item.score, sizeof(bits));
          uint8_t tmp[8];
          put(tmp, bits, 8);
          out.write(tmp, 8);
          writeText(out, item.member);
        }
        break;
      case RedisType::None:
        break;
    }
  }

  /// @tparam Source provides bool read(uint8_t*, size_t) and size_t open with
  /// the number of open bytes
  template <typename Source>
  static bool read(Source& in, StoredValue& value) {
    StoredString text, second;
    if (value.type() == RedisType::String) {
      return readText(in, value.str(), in.open);
    }
    while (in.open > 0) {
      double score = 0;
      if (value.type() == RedisType::ZSet) {
        uint8_t tmp[8];
        if (!in.read(tmp, 8)) return false;
        uint64_t bits = get(tmp, 8);
        memcpy(&score, &bits, sizeof(bits));
      }
      if (!readText(in, text)) return false;
      switch (value.type()) {
        case RedisType::List: value.list().push_back(std::move(text)); break;
        case RedisType::Set: value.set().insert(std::move(text)); break;
        case RedisType::ZSet: value.zset().insert(score, text); break;
        case RedisType::Hash:
          if (!readText(in, second)) return false;
          value.hash()[text] = std::move(second);
          break;
        default: return false;
      }
    }
    return true;
  }

 protected:
  template <typename Sink>
  static void writeText(Sink& out, const StoredString& text) {
    uint8_t tmp[4];
    put(tmp, text.size(), 4);
    out.write(tmp, 4);
    out.write((const uint8_t*)text.data(), text.size());
  }

  template <typename Source>
  static bool readText(Source& in, StoredString& text) {
    uint8_t tmp[4];
    return in.read(tmp, 4) && readText(in, text, (size_t)get(tmp, 4));
  }

  template <typename Source>
  static bool readText(Source& in, StoredString& text, size_t len) {
    // protects us from allocating the size of damaged data
    if (len > in.open) return false;
    text.assign(len, 0);
    return len == 0 || in.read((uint8_t*)&text[0], len);
  }
};

}  // namespace tinyredis
