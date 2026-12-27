#pragma once
#include "RedisKeyCommands.h"

namespace tinyredis {

/// String commands
/// @ingroup redis_internal
class RedisStringCommands : public RedisKeyCommands {
 protected:
  void setString(const StoredString& key, StoredString& value,
                 uint64_t expires = 0) {
    StoredValue& v = create(key, RedisType::String);
    v.str() = std::move(value);
    v.expires = expires;
    keyChanged(key);
  }

  /// Replies with the string or nil
  void writeString(Context& c, StoredValue* v) {
    if (v == nullptr) {
      c.out.nil();
    } else {
      c.out.bulk(v->str());
    }
  }

  void cmdGet(Context& c) {
    StoredValue* v;
    if (find(c, c.a[1], RedisType::String, v)) writeString(c, v);
  }

  /// Processes the options EX, PX, EXAT, PXAT.
  /// @return false if this is a different option
  bool isExpireOption(const StoredString& option, int& unit, bool& absolute) {
    bool ex = is(option, "ex"), exat = is(option, "exat");
    bool px = is(option, "px"), pxat = is(option, "pxat");
    if (!ex && !exat && !px && !pxat) return false;
    unit = ex || exat ? 1000 : 1;
    absolute = exat || pxat;
    return true;
  }

  /// Converts the expiration of SET, SETEX, GETEX: it must be > 0
  bool parseExpires(Context& c, const StoredString& arg, int unit,
                    bool absolute, int64_t& expires) {
    int64_t value;
    if (!argInt(c, arg, value)) return false;
    if (value <= 0) {
      invalidExpire(c);
      return false;
    }
    return toExpires(c, value, unit, absolute, expires);
  }

  void cmdSet(Context& c) {
    bool nx = false, xx = false, get = false, keepTtl = false;
    bool absolute = false;
    int unit = 0;
    const StoredString* expireArg = nullptr;
    for (size_t j = 3; j < c.a.size(); j++) {
      if (is(c.a[j], "nx") && !xx) {
        nx = true;
      } else if (is(c.a[j], "xx") && !nx) {
        xx = true;
      } else if (is(c.a[j], "get")) {
        get = true;
      } else if (is(c.a[j], "keepttl") && expireArg == nullptr) {
        keepTtl = true;
      } else if (j + 1 < c.a.size() && expireArg == nullptr && !keepTtl &&
                 isExpireOption(c.a[j], unit, absolute)) {
        expireArg = &c.a[++j];
      } else {
        return c.out.error(errors::kSyntax);
      }
    }
    int64_t expires = 0;
    if (expireArg != nullptr &&
        !parseExpires(c, *expireArg, unit, absolute, expires)) {
      return;
    }
    StoredValue* v = find(c.a[1]);
    if (get) {
      if (v != nullptr && v->type() != RedisType::String) {
        return c.out.error(errors::kWrongType);
      }
      writeString(c, v);
    }
    if ((nx && v != nullptr) || (xx && v == nullptr)) {
      if (!get) c.out.nil();
      return;
    }
    if (keepTtl && v != nullptr) expires = (int64_t)v->expires;
    if (expireArg != nullptr && expires <= (int64_t)now) {
      remove(c.a[1]);  // is already expired
    } else {
      setString(c.a[1], c.a[2], (uint64_t)expires);
    }
    if (!get) c.out.status("OK");
  }

  void cmdSetNx(Context& c) {
    if (find(c.a[1]) != nullptr) return c.out.integer(0);
    setString(c.a[1], c.a[2]);
    c.out.integer(1);
  }

  /// SETEX, PSETEX
  void cmdSetEx(Context& c) {
    int64_t expires;
    int unit = is(c.a[0], "psetex") ? 1 : 1000;
    if (!parseExpires(c, c.a[2], unit, false, expires)) return;
    setString(c.a[1], c.a[3], (uint64_t)expires);
    c.out.status("OK");
  }

  void cmdGetSet(Context& c) {
    StoredValue* v;
    if (!find(c, c.a[1], RedisType::String, v)) return;
    writeString(c, v);
    setString(c.a[1], c.a[2]);
  }

  void cmdGetDel(Context& c) {
    StoredValue* v;
    if (!find(c, c.a[1], RedisType::String, v)) return;
    writeString(c, v);
    if (v != nullptr) remove(c.a[1]);
  }

  void cmdGetEx(Context& c) {
    int unit = 0;
    bool absolute = false;
    bool persist = c.a.size() == 3 && is(c.a[2], "persist");
    bool hasExpire =
        c.a.size() == 4 && isExpireOption(c.a[2], unit, absolute);
    if (c.a.size() > 2 && !persist && !hasExpire) {
      return c.out.error(errors::kSyntax);
    }
    StoredValue* v;
    if (!find(c, c.a[1], RedisType::String, v)) return;
    if (v == nullptr) return c.out.nil();
    int64_t expires = 0;
    if (hasExpire && !parseExpires(c, c.a[3], unit, absolute, expires)) return;
    writeString(c, v);
    if (hasExpire && expires <= (int64_t)now) {
      remove(c.a[1]);
    } else if (hasExpire || (persist && v->expires != 0)) {
      v->expires = (uint64_t)expires;
      keyChanged(c.a[1]);
    }
  }

  void cmdMGet(Context& c) {
    c.out.array(c.a.size() - 1);
    for (size_t j = 1; j < c.a.size(); j++) {
      StoredValue* v = find(c.a[j]);
      if (v != nullptr && v->type() != RedisType::String) v = nullptr;
      writeString(c, v);
    }
  }

  /// MSET, MSETNX
  void cmdMSet(Context& c) {
    bool nx = is(c.a[0], "msetnx");
    if (c.a.size() % 2 == 0) {
      return c.out.error(wrongArgs(nx ? "msetnx" : "mset"));
    }
    for (size_t j = 1; nx && j < c.a.size(); j += 2) {
      if (find(c.a[j]) != nullptr) return c.out.integer(0);
    }
    for (size_t j = 1; j < c.a.size(); j += 2) setString(c.a[j], c.a[j + 1]);
    if (nx) {
      c.out.integer(1);
    } else {
      c.out.status("OK");
    }
  }

  void cmdAppend(Context& c) {
    StoredValue* v;
    if (!find(c, c.a[1], RedisType::String, v)) return;
    if (v == nullptr) v = &create(c.a[1], RedisType::String);
    if (v->str().size() + c.a[2].size() > (size_t)REDIS_MAX_BULK) {
      return c.out.error(errors::kTooBig);
    }
    v->str() += c.a[2];
    keyChanged(c.a[1]);
    c.out.integer((int64_t)v->str().size());
  }

  void cmdStrLen(Context& c) {
    StoredValue* v;
    if (!find(c, c.a[1], RedisType::String, v)) return;
    c.out.integer(v == nullptr ? 0 : (int64_t)v->str().size());
  }

  /// INCR, DECR, INCRBY, DECRBY
  void cmdIncr(Context& c) {
    int64_t delta = 1, value = 0;
    if (c.a.size() == 3 && !argInt(c, c.a[2], delta)) return;
    if (c.a[0][0] == 'd' || c.a[0][0] == 'D') {
      if (delta == INT64_MIN) {
        return c.out.error("ERR decrement would overflow");
      }
      delta = -delta;
    }
    StoredValue* v;
    if (!find(c, c.a[1], RedisType::String, v)) return;
    if (v != nullptr && !argInt(c, v->str(), value)) return;
    if (addOverflows(value, delta)) {
      return c.out.error("ERR increment or decrement would overflow");
    }
    if (v == nullptr) v = &create(c.a[1], RedisType::String);
    v->str() = fromInt(value + delta);
    keyChanged(c.a[1]);
    c.out.integer(value + delta);
  }

  void cmdIncrByFloat(Context& c) {
    double value = 0, delta;
    StoredValue* v;
    if (!find(c, c.a[1], RedisType::String, v)) return;
    if (v != nullptr && !argDouble(c, v->str(), value)) return;
    if (!argDouble(c, c.a[2], delta)) return;
    value += delta;
    if (isnan(value) || isinf(value)) return c.out.error(errors::kNaN);
    if (v == nullptr) v = &create(c.a[1], RedisType::String);
    v->str() = fromDouble(value);
    keyChanged(c.a[1]);
    c.out.bulk(v->str());
  }

  static StoredString fromDouble(double value) {
    char tmp[RedisUtil::kPlainSize];
    size_t len = RedisUtil::formatDouble(value, tmp, true);
    return StoredString(tmp, len);
  }

  /// Converts a range with negative indexes to from (inclusive) - to
  /// (exclusive). @return false if it is empty
  static bool toRange(int64_t start, int64_t stop, size_t size, size_t& from,
                      size_t& to) {
    int64_t len = (int64_t)size;
    if (start < 0) start += len;
    if (stop < 0) stop += len;
    if (start < 0) start = 0;
    if (stop >= len) stop = len - 1;
    if (start > stop || start >= len) return false;
    from = (size_t)start;
    to = (size_t)stop + 1;
    return true;
  }

  void cmdGetRange(Context& c) {
    int64_t start, stop;
    if (!argInt(c, c.a[2], start) || !argInt(c, c.a[3], stop)) return;
    StoredValue* v;
    if (!find(c, c.a[1], RedisType::String, v)) return;
    size_t from = 0, to = 0;
    if (v == nullptr || !toByteRange(start, stop, v->str().size(), from, to)) {
      return c.out.bulk("");
    }
    c.out.bulk(v->str().data() + from, to - from);
  }

  void cmdSetRange(Context& c) {
    int64_t offset;
    if (!argInt(c, c.a[2], offset)) return;
    if (offset < 0) return c.out.error("ERR offset is out of range");
    StoredValue* v;
    if (!find(c, c.a[1], RedisType::String, v)) return;
    const StoredString& data = c.a[3];
    if (data.empty()) {
      return c.out.integer(v == nullptr ? 0 : (int64_t)v->str().size());
    }
    if (offset > (int64_t)REDIS_MAX_BULK - (int64_t)data.size()) {
      return c.out.error(errors::kTooBig);
    }
    if (v == nullptr) v = &create(c.a[1], RedisType::String);
    StoredString& str = v->str();
    size_t end = (size_t)offset + data.size();
    if (str.size() < end) str.resize(end, 0);
    str.replace((size_t)offset, data.size(), data);
    keyChanged(c.a[1]);
    c.out.integer((int64_t)str.size());
  }

  bool parseBitOffset(Context& c, int64_t& offset) {
    if (toInt(c.a[2], offset) && offset >= 0 &&
        offset < (int64_t)REDIS_MAX_BULK * 8) {
      return true;
    }
    c.out.error("ERR bit offset is not an integer or out of range");
    return false;
  }

  void cmdGetBit(Context& c) {
    int64_t offset;
    if (!parseBitOffset(c, offset)) return;
    StoredValue* v;
    if (!find(c, c.a[1], RedisType::String, v)) return;
    size_t pos = (size_t)(offset / 8);
    if (v == nullptr || pos >= v->str().size()) return c.out.integer(0);
    c.out.integer(((uint8_t)v->str()[pos] >> (7 - offset % 8)) & 1);
  }

  void cmdSetBit(Context& c) {
    int64_t offset, bit;
    if (!parseBitOffset(c, offset)) return;
    if (!toInt(c.a[3], bit) || bit < 0 || bit > 1) {
      return c.out.error("ERR bit is not an integer or out of range");
    }
    StoredValue* v;
    if (!find(c, c.a[1], RedisType::String, v)) return;
    if (v == nullptr) v = &create(c.a[1], RedisType::String);
    StoredString& str = v->str();
    size_t pos = (size_t)(offset / 8);
    if (str.size() <= pos) str.resize(pos + 1, 0);
    uint8_t mask = (uint8_t)(1 << (7 - offset % 8));
    uint8_t old = (uint8_t)str[pos];
    str[pos] = (char)(bit ? old | mask : old & ~mask);
    keyChanged(c.a[1]);
    c.out.integer(old & mask ? 1 : 0);
  }

  /// BITCOUNT key [start end [BYTE | BIT]]
  void cmdBitCount(Context& c) {
    int64_t start = 0, stop = -1;
    bool isBit = false;
    if (c.a.size() == 3 || c.a.size() > 5) {
      return c.out.error(errors::kSyntax);
    }
    if (c.a.size() >= 4) {
      if (!argInt(c, c.a[2], start) || !argInt(c, c.a[3], stop)) return;
      if (c.a.size() == 5) {
        isBit = is(c.a[4], "bit");
        if (!isBit && !is(c.a[4], "byte")) {
          return c.out.error(errors::kSyntax);
        }
      }
    }
    StoredValue* v;
    if (!find(c, c.a[1], RedisType::String, v)) return;
    if (v == nullptr) return c.out.integer(0);
    const StoredString& str = v->str();
    size_t from, to;
    if (!toByteRange(start, stop, str.size() * (isBit ? 8 : 1), from, to)) {
      return c.out.integer(0);
    }
    if (!isBit) {
      from *= 8;
      to *= 8;
    }
    int64_t count = 0;
    for (size_t bit = from; bit < to; bit++) {
      if (((uint8_t)str[bit / 8] >> (7 - bit % 8)) & 1) count++;
    }
    c.out.integer(count);
  }

 private:
  /// Same as toRange, but the end of string ranges is limited to 0
  static bool toByteRange(int64_t start, int64_t stop, size_t size,
                          size_t& from, size_t& to) {
    if (start < 0 && stop < 0 && start > stop) return false;
    if (stop < 0 && stop + (int64_t)size < 0) stop = 0;
    return toRange(start, stop, size, from, to);
  }
};

}  // namespace tinyredis
