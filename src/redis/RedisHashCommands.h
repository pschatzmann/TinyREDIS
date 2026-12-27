#pragma once
#include "RedisStringCommands.h"

namespace tinyredis {

/// Hash commands
/// @ingroup redis_internal
class RedisHashCommands : public RedisStringCommands {
 protected:
  /// Provides the field or nullptr
  static StoredString* findField(StoredValue* v, const StoredString& field) {
    if (v == nullptr) return nullptr;
    auto it = v->hash().find(field);
    return it == v->hash().end() ? nullptr : &it->second;
  }

  static void writeField(Context& c, const StoredString* value) {
    if (value == nullptr) {
      c.out.nil();
    } else {
      c.out.bulk(*value);
    }
  }

  /// HSET, HMSET
  void cmdHSet(Context& c) {
    bool isHmset = is(c.a[0], "hmset");
    if (c.a.size() % 2 != 0) {
      return c.out.error(wrongArgs(isHmset ? "hmset" : "hset"));
    }
    StoredValue* v;
    if (!find(c, c.a[1], RedisType::Hash, v)) return;
    if (v == nullptr) v = &create(c.a[1], RedisType::Hash);
    size_t before = v->hash().size();
    for (size_t j = 2; j < c.a.size(); j += 2) {
      v->hash()[c.a[j]] = std::move(c.a[j + 1]);
    }
    keyChanged(c.a[1]);
    if (isHmset) {
      c.out.status("OK");
    } else {
      c.out.integer((int64_t)(v->hash().size() - before));
    }
  }

  void cmdHSetNx(Context& c) {
    StoredValue* v;
    if (!find(c, c.a[1], RedisType::Hash, v)) return;
    if (findField(v, c.a[2]) != nullptr) return c.out.integer(0);
    if (v == nullptr) v = &create(c.a[1], RedisType::Hash);
    v->hash()[c.a[2]] = std::move(c.a[3]);
    keyChanged(c.a[1]);
    c.out.integer(1);
  }

  void cmdHGet(Context& c) {
    StoredValue* v;
    if (!find(c, c.a[1], RedisType::Hash, v)) return;
    writeField(c, findField(v, c.a[2]));
  }

  void cmdHMGet(Context& c) {
    StoredValue* v;
    if (!find(c, c.a[1], RedisType::Hash, v)) return;
    c.out.array(c.a.size() - 2);
    for (size_t j = 2; j < c.a.size(); j++) {
      writeField(c, findField(v, c.a[j]));
    }
  }

  /// HGETALL, HKEYS, HVALS
  void cmdHGetAll(Context& c) {
    bool withKeys = !is(c.a[0], "hvals");
    bool withValues = !is(c.a[0], "hkeys");
    StoredValue* v;
    if (!find(c, c.a[1], RedisType::Hash, v)) return;
    if (v == nullptr) return c.out.array(0);
    c.out.array(v->hash().size() * (withKeys && withValues ? 2 : 1));
    for (auto& entry : v->hash()) {
      if (withKeys) c.out.bulk(entry.first);
      if (withValues) c.out.bulk(entry.second);
    }
  }

  void cmdHDel(Context& c) {
    StoredValue* v;
    if (!find(c, c.a[1], RedisType::Hash, v)) return;
    if (v == nullptr) return c.out.integer(0);
    int64_t count = 0;
    for (size_t j = 2; j < c.a.size(); j++) {
      count += (int64_t)v->hash().erase(c.a[j]);
    }
    if (count > 0) updated(c.a[1], *v);
    c.out.integer(count);
  }

  void cmdHExists(Context& c) {
    StoredValue* v;
    if (!find(c, c.a[1], RedisType::Hash, v)) return;
    c.out.integer(findField(v, c.a[2]) != nullptr ? 1 : 0);
  }

  void cmdHLen(Context& c) {
    StoredValue* v;
    if (!find(c, c.a[1], RedisType::Hash, v)) return;
    c.out.integer(v == nullptr ? 0 : (int64_t)v->hash().size());
  }

  void cmdHStrLen(Context& c) {
    StoredValue* v;
    if (!find(c, c.a[1], RedisType::Hash, v)) return;
    StoredString* value = findField(v, c.a[2]);
    c.out.integer(value == nullptr ? 0 : (int64_t)value->size());
  }

  void cmdHIncrBy(Context& c) {
    int64_t delta, value = 0;
    if (!argInt(c, c.a[3], delta)) return;
    StoredValue* v;
    if (!find(c, c.a[1], RedisType::Hash, v)) return;
    StoredString* field = findField(v, c.a[2]);
    if (field != nullptr &&
        !argInt(c, *field, value, "ERR hash value is not an integer")) {
      return;
    }
    if (addOverflows(value, delta)) {
      return c.out.error("ERR increment or decrement would overflow");
    }
    if (v == nullptr) v = &create(c.a[1], RedisType::Hash);
    v->hash()[c.a[2]] = fromInt(value + delta);
    keyChanged(c.a[1]);
    c.out.integer(value + delta);
  }

  void cmdHIncrByFloat(Context& c) {
    double delta, value = 0;
    if (!argDouble(c, c.a[3], delta)) return;
    if (isinf(delta)) return c.out.error("ERR value is NaN or Infinity");
    StoredValue* v;
    if (!find(c, c.a[1], RedisType::Hash, v)) return;
    StoredString* field = findField(v, c.a[2]);
    if (field != nullptr &&
        !argDouble(c, *field, value, "ERR hash value is not a float")) {
      return;
    }
    value += delta;
    if (isnan(value) || isinf(value)) return c.out.error(errors::kNaN);
    if (v == nullptr) v = &create(c.a[1], RedisType::Hash);
    StoredString& result = v->hash()[c.a[2]];
    result = fromDouble(value);
    keyChanged(c.a[1]);
    c.out.bulk(result);
  }

  /// Provides all fields at once, like the official server for small hashes
  void cmdHScan(Context& c) {
    ScanOptions opt;
    if (!parseScan(c, 2, opt)) return;
    StoredValue* v;
    if (!find(c, c.a[1], RedisType::Hash, v)) return;
    size_t count = 0;
    if (v != nullptr) {
      for (auto& entry : v->hash()) {
        if (opt.isMatch(entry.first)) count++;
      }
    }
    c.out.array(2);
    c.out.bulk("0");
    c.out.array(count * (opt.noValues ? 1 : 2));
    if (v == nullptr) return;
    for (auto& entry : v->hash()) {
      if (!opt.isMatch(entry.first)) continue;
      c.out.bulk(entry.first);
      if (!opt.noValues) c.out.bulk(entry.second);
    }
  }
};

}  // namespace tinyredis
