#pragma once
#include "RedisKey.h"

namespace tinyredis {

/**
 * @brief Text on the server, inspired by std::string: parts of it can be read or
 * changed without transferring the complete text. It might contain binary data.
 * @ingroup redis_collections
 */
class RedisString : public RedisKey {
 public:
  using value_type = char;
  using iterator = RedisIterator<char>;
  using const_iterator = iterator;
  static constexpr size_t npos = (size_t)-1;

  RedisString(RedisClient& client, const RedisArg& key) : RedisKey(client, key) {}
  RedisString(const RedisString&) = default;

  /// Provides the complete text: empty if it does not exist or for errors
  std::string str() const {
    std::string result;
    convert(client.get(name), result);
    return result;
  }
  operator std::string() const { return str(); }

  /// Replaces the complete text. @return false if there was an error
  bool assign(const RedisArg& text) { return client.set(name, text); }
  RedisString& operator=(const RedisArg& text) {
    assign(text);
    return *this;
  }
  /// Copies the text
  RedisString& operator=(const RedisString& other) {
    assign(other.str());
    return *this;
  }

  /// Adds some text at the end. @return false if there was an error
  bool append(const RedisArg& text) { return !client.append(name, text).isError(); }
  RedisString& operator+=(const RedisArg& text) {
    append(text);
    return *this;
  }
  /// Adds a character at the end
  bool push_back(char c) { return append(RedisArg((const uint8_t*)&c, 1)); }

  size_t size() const { return (size_t)client.command("STRLEN", name).toInt(); }
  size_t length() const { return size(); }
  bool empty() const { return size() == 0; }

  /// Provides a part of the text
  std::string substr(size_t pos, size_t count = npos) const {
    std::string result;
    if (count == 0) return result;
    long long last = count == npos ? -1 : (long long)pos + (long long)count - 1;
    convert(client.command("GETRANGE", name, pos, last), result);
    return result;
  }

  /// Provides a single character: 0 if it does not exist
  char operator[](size_t pos) const {
    std::string result = substr(pos, 1);
    return result.empty() ? 0 : result[0];
  }
  char at(size_t pos) const { return (*this)[pos]; }
  /// First character
  char front() const { return (*this)[0]; }
  /// Last character
  char back() const {
    std::string result;
    convert(client.command("GETRANGE", name, -1, -1), result);
    return result.empty() ? 0 : result[0];
  }

  /// Compares the complete text: 0 = equal
  int compare(const RedisArg& text) const {
    return str().compare(0, npos, text.data(), text.size());
  }
  bool operator==(const RedisArg& text) const { return compare(text) == 0; }
  bool operator!=(const RedisArg& text) const { return compare(text) != 0; }

  /// Position of the first occurrence or npos
  size_t find(const RedisArg& text, size_t pos = 0) const {
    return str().find(text.data(), pos, text.size());
  }
  /// Position of the last occurrence or npos
  size_t rfind(const RedisArg& text, size_t pos = npos) const {
    return str().rfind(text.data(), pos, text.size());
  }
  bool contains(const RedisArg& text) const { return find(text) != npos; }
  bool starts_with(const RedisArg& text) const {
    return substr(0, text.size()) == std::string(text.data(), text.size());
  }
  bool ends_with(const RedisArg& text) const {
    std::string all = str();
    return all.size() >= text.size() &&
           all.compare(all.size() - text.size(), npos, text.data(), text.size()) == 0;
  }

  // The following functions read and write the complete text. If it was changed
  // by others at the same time they are repeated

  /// Replaces a part of the text
  /// @return false if the position is not valid or if there was an error
  bool replace(size_t pos, size_t count, const RedisArg& text) {
    return modify([&](std::string& all) {
      if (pos > all.size()) return fail("ERR index out of range");
      all.replace(pos, count, text.data(), text.size());
      return true;
    });
  }
  /// Inserts some text before the indicated position
  bool insert(size_t pos, const RedisArg& text) { return replace(pos, 0, text); }
  /// Removes a part of the text
  bool erase(size_t pos, size_t count = npos) { return replace(pos, count, ""); }
  /// Removes the last character. @return false if the text is empty
  bool pop_back() {
    return modify([](std::string& all) {
      if (all.empty()) return false;
      all.erase(all.size() - 1);
      return true;
    });
  }
  /// Changes the size: removes the end or adds the indicated character
  bool resize(size_t size, char c = 0) {
    return modify([&](std::string& all) {
      all.resize(size, c);
      return true;
    });
  }

  /// Iterates over the characters
  iterator begin() const {
    RedisString self(*this);
    size_t start = 0;
    return iterator([self, start](std::vector<char>& page) mutable {
      std::string text = self.substr(start, REDIS_IO_BUFFER);
      page.assign(text.begin(), text.end());
      start += REDIS_IO_BUFFER;
      return text.size() == REDIS_IO_BUFFER;
    });
  }
  iterator end() const { return iterator(); }
  const_iterator cbegin() const { return begin(); }
  const_iterator cend() const { return end(); }

  /// Overwrites the text at the indicated position: gaps are filled with 0
  /// @return false if there was an error
  bool overwrite(size_t pos, const RedisArg& text) {
    return !client.command("SETRANGE", name, pos, text).isError();
  }
};

}  // namespace tinyredis
