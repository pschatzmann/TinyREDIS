#pragma once
#include "RedisUtil.h"

namespace tinyredis {

/**
 * @brief Writes values in the Redis protocol (RESP2) to an Arduino Print
 * object (e.g. a WiFiClient). The data is buffered until flush() is called.
 * @ingroup redis_internal
 */
class RespWriter {
 public:
  explicit RespWriter(Print& out) : p_out(&out) {}
  /// Stops writing as soon as the client is disconnected
  explicit RespWriter(Client& client) : p_out(&client), p_client(&client) {}
  RespWriter(const RespWriter&) = delete;
  RespWriter& operator=(const RespWriter&) = delete;

  /// Simple string: e.g. +OK
  void status(const char* text) { line('+', text, strlen(text)); }
  /// Error with an error code: e.g. ERR syntax error
  void error(const char* text) { line('-', text, strlen(text)); }
  template <typename S>
  void error(const S& text) {
    line('-', text.data(), text.size());
  }
  void integer(int64_t value) { number(':', value); }
  void array(size_t size) { number('*', (int64_t)size); }
  void nil() { raw("$-1\r\n", 5); }
  void nilArray() { raw("*-1\r\n", 5); }
  void bulk(const char* data, size_t len) {
    number('$', (int64_t)len);
    raw(data, len);
    raw("\r\n", 2);
  }
  void bulk(const char* text) { bulk(text, strlen(text)); }
  template <typename S>
  void bulk(const S& text) {
    bulk(text.data(), text.size());
  }
  void bulkInt(int64_t value) {
    char tmp[RedisUtil::kNumberSize];
    size_t len = RedisUtil::formatInt(value, tmp);
    bulk(tmp, len);
  }
  void bulkDouble(double value) {
    char tmp[RedisUtil::kNumberSize];
    size_t len = RedisUtil::formatDouble(value, tmp);
    bulk(tmp, len);
  }

  /// Sends all buffered data
  bool flush() {
    const uint8_t* data = buffer;
    size_t open = used;
    if (open > 0) flushes++;
    used = 0;
    uint32_t start = millis();
    while (open > 0 && !failed) {
      size_t n = p_out->write(data, open);
      // some implementations report errors as (size_t)-1
      if (n > 0 && n <= open) {
        data += n;
        open -= n;
        start = millis();
      } else if ((uint32_t)millis() - start >= REDIS_WRITE_TIMEOUT ||
                 (p_client != nullptr && !p_client->connected())) {
        failed = true;
      } else {
        delay(1);
      }
    }
    return !failed;
  }

  /// Remembers the actual position for rewind()
  void mark() {
    markPosition = used;
    markFlushes = flushes;
  }

  /// Drops the output since mark(). @return false if it has already been sent
  bool rewind() {
    if (markFlushes != flushes) return false;
    used = markPosition;
    return true;
  }

  /// True if the peer did not accept the data: the connection is not usable
  bool hasFailed() const { return failed; }

  /// Prepares the writer for a new connection
  void reset() {
    used = 0;
    failed = false;
  }

 protected:
  Print* p_out;
  Client* p_client = nullptr;
  size_t used = 0;
  uint32_t flushes = 0;
  size_t markPosition = 0;
  uint32_t markFlushes = 0;
  bool failed = false;
  uint8_t buffer[REDIS_IO_BUFFER];

  void raw(const char* data, size_t len) {
    while (len > 0 && !failed) {
      size_t n = sizeof(buffer) - used;
      if (n > len) n = len;
      memcpy(buffer + used, data, n);
      used += n;
      data += n;
      len -= n;
      if (used == sizeof(buffer)) flush();
    }
  }

  void number(char type, int64_t value) {
    char tmp[RedisUtil::kNumberSize];
    size_t len = RedisUtil::formatInt(value, tmp);
    line(type, tmp, len);
  }

  /// A line must not contain any line breaks
  void line(char type, const char* text, size_t len) {
    raw(&type, 1);
    for (size_t j = 0; j < len; j++) {
      char c = text[j] == '\r' || text[j] == '\n' ? ' ' : text[j];
      raw(&c, 1);
    }
    raw("\r\n", 2);
  }
};

}  // namespace tinyredis
