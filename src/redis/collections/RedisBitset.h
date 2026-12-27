#pragma once
#include "RedisKey.h"

namespace tinyredis {

/**
 * @brief Flags on the server, inspired by std::bitset: 8 flags need 1 byte. The
 * number of flags is defined in the constructor.
 * @ingroup redis_collections
 */
class RedisBitset : public RedisKey {
 public:
  /**
   * @brief Result of the operator[]: reads or writes the flag on the server
   */
  class Reference {
   public:
    Reference(RedisBitset& bits, size_t pos) : bits(bits), pos(pos) {}
    Reference(const Reference&) = default;
    operator bool() const { return bits.test(pos); }
    Reference& operator=(bool value) {
      bits.set(pos, value);
      return *this;
    }
    Reference& operator=(const Reference& other) { return *this = (bool)other; }

   protected:
    RedisBitset& bits;
    size_t pos;
  };

  RedisBitset(RedisClient& client, const RedisArg& key, size_t size)
      : RedisKey(client, key), count_(size) {}

  /// Number of flags
  size_t size() const { return count_; }

  /// @return false if the position is not valid or if there was an error
  bool test(size_t pos) const {
    return check(pos) && client.command("GETBIT", name, pos).toInt() > 0;
  }
  Reference operator[](size_t pos) { return Reference(*this, pos); }
  bool operator[](size_t pos) const { return test(pos); }

  /// Changes a flag. @return false if the position is not valid or if there was
  /// an error
  bool set(size_t pos, bool value = true) {
    return check(pos) && !client.command("SETBIT", name, pos, value).isError();
  }
  bool reset(size_t pos) { return set(pos, false); }
  /// Sets all flags
  bool set() {
    std::string text(byteCount(), (char)0xFF);
    maskEnd(text);
    return client.set(name, text);
  }
  /// Inverts a flag. @return false if there was an error
  bool flip(size_t pos) {
    return check(pos) && modify([this, pos](std::string& text) {
      text.resize(byteCount());
      text[pos / 8] ^= (char)(0x80 >> (pos % 8));
      return true;
    });
  }
  /// Inverts all flags. @return false if there was an error
  bool flip() {
    return modify([this](std::string& text) {
      text.resize(byteCount());
      for (char& c : text) c = (char)~c;
      maskEnd(text);
      return true;
    });
  }
  /// Resets all flags
  bool reset() { return clear(); }

  /// Sets the flag and provides the prior value: this is executed by the server
  /// in a single step, so it can be used by multiple devices
  bool exchange(size_t pos, bool value) {
    return check(pos) && client.command("SETBIT", name, pos, value).toInt() > 0;
  }

  /// Number of flags which are set
  size_t count() const { return (size_t)client.command("BITCOUNT", name).toInt(); }
  bool any() const { return count() > 0; }
  bool none() const { return count() == 0; }
  bool all() const { return count() == count_; }

  /// Provides all flags as text with 0 and 1: like in the STL the last character
  /// is the flag at the position 0
  std::string to_string() const {
    std::string text;
    convert(client.get(name), text);
    std::string result(count_, '0');
    for (size_t j = 0; j < count_; j++) {
      if (isSet(text, j)) result[count_ - 1 - j] = '1';
    }
    return result;
  }
  /// Provides the first 64 flags as number: position 0 is the lowest bit
  unsigned long long to_ullong() const {
    std::string text;
    convert(client.get(name), text);
    unsigned long long result = 0;
    for (size_t j = 0; j < count_ && j < 64; j++) {
      if (isSet(text, j)) result |= 1ULL << j;
    }
    return result;
  }
  unsigned long to_ulong() const { return (unsigned long)to_ullong(); }

 protected:
  size_t count_;

  size_t byteCount() const { return (count_ + 7) / 8; }
  static bool isSet(const std::string& text, size_t pos) {
    return pos / 8 < text.size() && (text[pos / 8] & (0x80 >> (pos % 8))) != 0;
  }
  /// Resets the unused bits of the last byte
  void maskEnd(std::string& text) const {
    if (count_ % 8 != 0) text.back() &= (char)(0xFF << (8 - count_ % 8));
  }

  bool check(size_t pos) const {
    return pos < count_ || fail("ERR index out of range");
  }
};

}  // namespace tinyredis
