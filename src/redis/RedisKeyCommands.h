#pragma once
#include "RedisStore.h"

namespace tinyredis {

/// Commands which work with any type of key
/// @ingroup redis_internal
class RedisKeyCommands : public RedisStore {
 protected:
  /// Options of the SCAN commands
  struct ScanOptions {
    int64_t cursor = 0;
    int64_t count = 10;
    const StoredString* match = nullptr;
    const StoredString* type = nullptr;
    bool noValues = false;

    bool isMatch(const StoredString& text) const {
      return match == nullptr || RedisUtil::match(*match, text);
    }
  };

  bool parseScan(Context& c, size_t pos, ScanOptions& opt) {
    if (!toInt(c.a[pos], opt.cursor) || opt.cursor < 0) {
      c.out.error("ERR invalid cursor");
      return false;
    }
    for (size_t j = pos + 1; j < c.a.size(); j++) {
      bool hasValue = j + 1 < c.a.size();
      if (is(c.a[j], "count") && hasValue) {
        if (!argInt(c, c.a[++j], opt.count)) return false;
        if (opt.count < 1) {
          c.out.error(errors::kSyntax);
          return false;
        }
      } else if (is(c.a[j], "match") && hasValue) {
        opt.match = &c.a[++j];
      } else if (is(c.a[j], "type") && hasValue && pos == 1) {
        opt.type = &c.a[++j];
      } else if (is(c.a[j], "novalues") && is(c.a[0], "hscan")) {
        opt.noValues = true;
      } else {
        c.out.error(errors::kSyntax);
        return false;
      }
    }
    return true;
  }

  static const char* typeName(RedisType type) {
    switch (type) {
      case RedisType::String: return "string";
      case RedisType::List: return "list";
      case RedisType::Hash: return "hash";
      case RedisType::Set: return "set";
      case RedisType::ZSet: return "zset";
      default: return "none";
    }
  }

  void cmdDel(Context& c) {
    int64_t count = 0;
    for (size_t j = 1; j < c.a.size(); j++) {
      if (remove(c.a[j])) count++;
    }
    c.out.integer(count);
  }

  void cmdExists(Context& c) {
    int64_t count = 0;
    for (size_t j = 1; j < c.a.size(); j++) {
      if (find(c.a[j]) != nullptr) count++;
    }
    c.out.integer(count);
  }

  void cmdType(Context& c) {
    StoredValue* v = find(c.a[1]);
    c.out.status(typeName(v == nullptr ? RedisType::None : v->type()));
  }

  void cmdKeys(Context& c) {
    // we determine the size first, so that we do not need any memory
    size_t count = 0;
    for (auto& entry : keys) {
      if (isKeyMatch(c, entry)) count++;
    }
    c.out.array(count);
    for (auto& entry : keys) {
      if (isKeyMatch(c, entry)) c.out.bulk(entry.first.name);
    }
  }

  void cmdScan(Context& c) {
    ScanOptions opt;
    if (!parseScan(c, 1, opt)) return;
    auto isSelected = [&](RedisKeyspace::value_type& entry) {
      return !isExpired(entry.second) && opt.isMatch(entry.first.name) &&
             (opt.type == nullptr ||
              is(*opt.type, typeName(entry.second.type())));
    };
    auto begin = opt.cursor > (int64_t)UINT32_MAX
                     ? keys.end()
                     : keys.lower_bound(StoredKey((uint32_t)opt.cursor));
    auto end = begin;
    size_t found = 0;
    uint32_t lastHash = 0;
    // keys with the same hash must be returned together
    for (int64_t n = 0; end != keys.end() &&
                        (n < opt.count || end->first.hash == lastHash);
         n++, ++end) {
      lastHash = end->first.hash;
      if (isSelected(*end)) found++;
    }
    c.out.array(2);
    c.out.bulkInt(end == keys.end() ? 0 : (int64_t)end->first.hash);
    c.out.array(found);
    for (auto it = begin; it != end; ++it) {
      if (isSelected(*it)) c.out.bulk(it->first.name);
    }
  }

  void cmdRandomKey(Context& c) {
    while (!keys.empty()) {
      auto it = keys.begin();
      std::advance(it, randomNumber(keys.size()));
      if (!isExpired(it->second)) return c.out.bulk(it->first.name);
      keyChanged(it->first.name);
      keys.erase(it);
      expiredKeys++;
    }
    c.out.nil();
  }

  /// RENAME, RENAMENX
  void cmdRename(Context& c) {
    bool nx = is(c.a[0], "renamenx");
    StoredValue* source = find(c.a[1]);
    if (source == nullptr) return c.out.error(errors::kNoKey);
    if (nx && find(c.a[2]) != nullptr) return c.out.integer(0);
    if (c.a[1] != c.a[2]) {
      StoredValue value(std::move(*source));
      remove(c.a[2]);
      keyChanged(c.a[1]);
      keyChanged(c.a[2]);
      keys.erase(StoredKey(c.a[1]));
      keys[StoredKey(c.a[2])] = std::move(value);
    }
    if (nx) {
      c.out.integer(1);
    } else {
      c.out.status("OK");
    }
  }

  void cmdCopy(Context& c) {
    bool replace = false;
    for (size_t j = 3; j < c.a.size(); j++) {
      if (is(c.a[j], "replace")) {
        replace = true;
      } else if (is(c.a[j], "db") && j + 1 < c.a.size()) {
        int64_t db;
        if (!argInt(c, c.a[++j], db)) return;
        if (db != 0) return c.out.error("ERR DB index is out of range");
      } else {
        return c.out.error(errors::kSyntax);
      }
    }
    if (c.a[1] == c.a[2]) {
      return c.out.error("ERR source and destination objects are the same");
    }
    StoredValue* source = find(c.a[1]);
    if (source == nullptr || (!replace && find(c.a[2]) != nullptr)) {
      return c.out.integer(0);
    }
    StoredValue copy = source->clone();
    keys[StoredKey(c.a[2])] = std::move(copy);
    keyChanged(c.a[2]);
    c.out.integer(1);
  }

  /// Calculates the expiration in ms of our internal clock.
  /// @param c the errors are reported to this client
  /// @param value duration or timestamp
  /// @param unit 1000 for seconds, 1 for ms
  /// @param absolute value is a unix timestamp
  /// @param result might be in the past
  /// @return false if there was an error
  bool toExpires(Context& c, int64_t value, int unit, bool absolute,
                 int64_t& result) {
    int64_t base = (int64_t)now;
    bool valid = value <= INT64_MAX / unit && value >= INT64_MIN / unit;
    if (absolute) {
      uint64_t time = unixTime();
      if (time == 0) {
        c.out.error("ERR the time is not known: call setTime()");
        return false;
      }
      base -= (int64_t)time;
    }
    if (valid && addOverflows(value * unit, base)) {
      // timestamps can not be too far in the past
      if (absolute && value < 0) {
        result = 0;
        return true;
      }
      valid = false;
    }
    if (!valid) {
      invalidExpire(c);
      return false;
    }
    result = value * unit + base;
    return true;
  }

  void invalidExpire(Context& c) {
    StoredString error("ERR invalid expire time in '");
    error += lower(c.a[0].c_str());
    error += "' command";
    c.out.error(error);
  }

  /// EXPIRE, PEXPIRE, EXPIREAT, PEXPIREAT
  void cmdExpire(Context& c) {
    bool nx = false, xx = false, gt = false, lt = false;
    bool isMs = c.a[0][0] == 'p' || c.a[0][0] == 'P';
    bool absolute = c.a[0].size() >= 8;
    int64_t value, expires;
    for (size_t j = 3; j < c.a.size(); j++) {
      if (is(c.a[j], "nx")) {
        nx = true;
      } else if (is(c.a[j], "xx")) {
        xx = true;
      } else if (is(c.a[j], "gt")) {
        gt = true;
      } else if (is(c.a[j], "lt")) {
        lt = true;
      } else {
        StoredString error("ERR Unsupported option ");
        error += c.a[j];
        return c.out.error(error);
      }
    }
    if (nx && (xx || gt || lt)) {
      return c.out.error(
          "ERR NX and XX, GT or LT options at the same time are not "
          "compatible");
    }
    if (gt && lt) {
      return c.out.error(
          "ERR GT and LT options at the same time are not compatible");
    }
    if (!argInt(c, c.a[2], value)) return;
    if (!toExpires(c, value, isMs ? 1 : 1000, absolute, expires)) return;
    StoredValue* v = find(c.a[1]);
    if (v == nullptr) return c.out.integer(0);
    int64_t current = (int64_t)v->expires;  // 0 = never
    if ((nx && current != 0) || (xx && current == 0) ||
        (gt && (current == 0 || expires <= current)) ||
        (lt && current != 0 && expires >= current)) {
      return c.out.integer(0);
    }
    if (expires <= (int64_t)now) {
      remove(c.a[1]);
    } else {
      v->expires = (uint64_t)expires;
      keyChanged(c.a[1]);
    }
    c.out.integer(1);
  }

  /// TTL, PTTL, EXPIRETIME, PEXPIRETIME
  void cmdTtl(Context& c) {
    bool isMs = c.a[0][0] == 'p' || c.a[0][0] == 'P';
    bool absolute = c.a[0].size() > 4;
    StoredValue* v = find(c.a[1]);
    if (v == nullptr) return c.out.integer(-2);
    if (v->expires == 0) return c.out.integer(-1);
    uint64_t result = v->expires - now;
    if (absolute) result += unixTime();
    c.out.integer((int64_t)(isMs ? result : (result + 500) / 1000));
  }

  void cmdPersist(Context& c) {
    StoredValue* v = find(c.a[1]);
    if (v == nullptr || v->expires == 0) return c.out.integer(0);
    v->expires = 0;
    keyChanged(c.a[1]);
    c.out.integer(1);
  }

 private:
  bool isKeyMatch(Context& c, RedisKeyspace::value_type& entry) {
    return !isExpired(entry.second) &&
           RedisUtil::match(c.a[1], entry.first.name);
  }
};

}  // namespace tinyredis
