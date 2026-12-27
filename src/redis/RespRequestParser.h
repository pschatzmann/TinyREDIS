#pragma once
#include "RedisTypes.h"
#include "RedisUtil.h"

namespace tinyredis {

/**
 * @brief Incremental parser for the requests of the clients: RESP arrays of
 * bulk strings and inline commands (e.g. typed in telnet). It never blocks: the
 * data can be provided in pieces of any size.
 * @ingroup redis_internal
 */
class RespRequestParser {
 public:
  enum class Result { Incomplete, Ready, Error };

  /// Processes the data until a command is complete.
  /// @param data received data
  /// @param len number of received bytes
  /// @param consumed number of processed bytes
  Result parse(const uint8_t* data, size_t len, size_t& consumed) {
    consumed = 0;
    while (consumed < len) {
      if (state == State::Data) {
        size_t n = len - consumed;
        size_t open = bulkLen - args_.back().size();
        if (n > open) n = open;
        args_.back().append((const char*)data + consumed, n);
        consumed += n;
        if (args_.back().size() == bulkLen) state = State::DataEnd;
        continue;
      }
      char c = (char)data[consumed++];
      if (state == State::DataEnd) {
        // skip \r\n
        if (c != '\n') continue;
        state = State::BulkSize;
        if (args_.size() == expected) return Result::Ready;
        continue;
      }
      if (c != '\n') {
        if (line.size() >= maxLine()) {
          return fail(state == State::Start && line[0] != '*'
                          ? "too big inline request"
                      : state == State::Start ? "too big mbulk count string"
                                              : "too big bulk count string");
        }
        line.push_back(c);
        continue;
      }
      if (!line.empty() && line.back() == '\r') line.pop_back();
      Result result = processLine();
      if (result != Result::Incomplete) return result;
    }
    return Result::Incomplete;
  }

  /// Command after parse() has returned Ready
  RedisArgs& args() { return args_; }

  /// Error message after parse() has returned Error
  const char* error() const { return errorText; }

  /// Prepares the parser for the next command
  void reset() {
    RedisArgs().swap(args_);
    StoredString().swap(line);
    state = State::Start;
    total = 0;
  }

 protected:
  enum class State { Start, BulkSize, Data, DataEnd };
  State state = State::Start;
  RedisArgs args_;
  StoredString line;
  size_t expected = 0;
  size_t bulkLen = 0;
  size_t total = 0;
  const char* errorText = "";

  Result fail(const char* msg) {
    errorText = msg;
    return Result::Error;
  }

  size_t maxLine() const {
    // sizes are short, but inline commands contain the data
    if (state != State::Start || (!line.empty() && line[0] == '*')) return 32;
    return REDIS_MAX_BULK < 65536 ? REDIS_MAX_BULK : 65536;
  }

  Result processLine() {
    int64_t value = 0;
    if (state == State::BulkSize) {
      if (line.empty() || line[0] != '$') {
        static char msg[] = "expected '$', got ' '";
        msg[sizeof(msg) - 3] = line.empty() ? ' ' : line[0];
        return fail(msg);
      }
      if (!RedisUtil::parseInt(line.data() + 1, line.size() - 1, value) ||
          value < 0 || value > (int64_t)REDIS_MAX_BULK ||
          total + (size_t)value > (size_t)REDIS_MAX_REQUEST) {
        return fail("invalid bulk length");
      }
      line.clear();
      bulkLen = (size_t)value;
      total += bulkLen;
      args_.emplace_back();
      args_.back().reserve(bulkLen);
      state = bulkLen == 0 ? State::DataEnd : State::Data;
      return Result::Incomplete;
    }
    if (!line.empty() && line[0] == '*') {
      if (!RedisUtil::parseInt(line.data() + 1, line.size() - 1, value) ||
          value > (int64_t)REDIS_MAX_ARGS) {
        return fail("invalid multibulk length");
      }
      line.clear();
      if (value <= 0) return Result::Incomplete;
      expected = (size_t)value;
      state = State::BulkSize;
      return Result::Incomplete;
    }
    if (!split()) return fail("unbalanced quotes in request");
    line.clear();
    return args_.empty() ? Result::Incomplete : Result::Ready;
  }

  static int hex(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    c = (char)tolower((unsigned char)c);
    return c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
  }

  /// Splits an inline command: supports "a\n\x00" and 'b'
  bool split() {
    size_t pos = 0, len = line.size();
    while (true) {
      while (pos < len && isspace((unsigned char)line[pos])) pos++;
      if (pos >= len) return true;
      if (args_.size() >= (size_t)REDIS_MAX_ARGS) return false;
      args_.emplace_back();
      StoredString& arg = args_.back();
      char quote = 0;
      while (true) {
        if (pos >= len) {
          if (quote) return false;
          break;
        }
        char c = line[pos++];
        if (quote == '"' && c == '\\' && pos < len) {
          c = line[pos++];
          if (c == 'x' && pos + 1 < len && hex(line[pos]) >= 0 &&
              hex(line[pos + 1]) >= 0) {
            c = (char)(hex(line[pos]) * 16 + hex(line[pos + 1]));
            pos += 2;
          } else {
            switch (c) {
              case 'n': c = '\n'; break;
              case 'r': c = '\r'; break;
              case 't': c = '\t'; break;
              case 'b': c = '\b'; break;
              case 'a': c = '\a'; break;
            }
          }
          arg.push_back(c);
        } else if (quote == '\'' && c == '\\' && pos < len &&
                   line[pos] == '\'') {
          arg.push_back('\'');
          pos++;
        } else if (quote && c == quote) {
          // the closing quote must be followed by a blank
          if (pos < len && !isspace((unsigned char)line[pos])) return false;
          break;
        } else if (!quote && isspace((unsigned char)c)) {
          break;
        } else if (!quote && (c == '"' || c == '\'')) {
          quote = c;
        } else {
          arg.push_back(c);
        }
      }
    }
  }
};

}  // namespace tinyredis
