#pragma once
#include "RedisListCommands.h"

namespace tinyredis {

/// Set commands
/// @ingroup redis_internal
class RedisSetCommands : public RedisListCommands {
 protected:
  static bool contains(StoredValue* v, const StoredString& member) {
    return v != nullptr && v->set().count(member) > 0;
  }

  void cmdSAdd(Context& c) {
    StoredValue* v;
    if (!find(c, c.a[1], RedisType::Set, v)) return;
    if (v == nullptr) v = &create(c.a[1], RedisType::Set);
    size_t before = v->set().size();
    for (size_t j = 2; j < c.a.size(); j++) {
      v->set().insert(std::move(c.a[j]));
    }
    size_t added = v->set().size() - before;
    if (added > 0) keyChanged(c.a[1]);
    c.out.integer((int64_t)added);
  }

  void cmdSRem(Context& c) {
    StoredValue* v;
    if (!find(c, c.a[1], RedisType::Set, v)) return;
    if (v == nullptr) return c.out.integer(0);
    int64_t count = 0;
    for (size_t j = 2; j < c.a.size(); j++) {
      count += (int64_t)v->set().erase(c.a[j]);
    }
    if (count > 0) updated(c.a[1], *v);
    c.out.integer(count);
  }

  void cmdSIsMember(Context& c) {
    StoredValue* v;
    if (!find(c, c.a[1], RedisType::Set, v)) return;
    c.out.integer(contains(v, c.a[2]) ? 1 : 0);
  }

  void cmdSMIsMember(Context& c) {
    StoredValue* v;
    if (!find(c, c.a[1], RedisType::Set, v)) return;
    c.out.array(c.a.size() - 2);
    for (size_t j = 2; j < c.a.size(); j++) {
      c.out.integer(contains(v, c.a[j]) ? 1 : 0);
    }
  }

  void cmdSMembers(Context& c) {
    StoredValue* v;
    if (!find(c, c.a[1], RedisType::Set, v)) return;
    if (v == nullptr) return c.out.array(0);
    writeAll(c, v->set());
  }

  void cmdSCard(Context& c) {
    StoredValue* v;
    if (!find(c, c.a[1], RedisType::Set, v)) return;
    c.out.integer(v == nullptr ? 0 : (int64_t)v->set().size());
  }

  static StoredSet::iterator randomMember(StoredSet& set) {
    return std::next(set.begin(), (long)randomNumber(set.size()));
  }

  void cmdSPop(Context& c) {
    int64_t count = 1;
    bool hasCount = c.a.size() == 3;
    if (c.a.size() > 3) return c.out.error(errors::kSyntax);
    if (hasCount && !argCount(c, c.a[2], count)) return;
    StoredValue* v;
    if (!find(c, c.a[1], RedisType::Set, v)) return;
    if (v == nullptr) {
      if (hasCount) {
        c.out.array(0);
      } else {
        c.out.nil();
      }
      return;
    }
    StoredSet& set = v->set();
    if (count > (int64_t)set.size()) count = (int64_t)set.size();
    if (hasCount) c.out.array((size_t)count);
    if (count == 0) return;
    for (int64_t j = 0; j < count; j++) {
      auto it = randomMember(set);
      c.out.bulk(*it);
      set.erase(it);
    }
    updated(c.a[1], *v);
  }

  /// A negative count might provide the same member multiple times
  void cmdSRandMember(Context& c) {
    int64_t count = 0;
    bool hasCount = c.a.size() == 3;
    if (c.a.size() > 3) return c.out.error(errors::kSyntax);
    if (hasCount && !argInt(c, c.a[2], count)) return;
    if (count < -(int64_t)(REDIS_MAX_BULK)) {
      return c.out.error("ERR value is out of range");
    }
    StoredValue* v;
    if (!find(c, c.a[1], RedisType::Set, v)) return;
    if (v == nullptr) {
      if (hasCount) {
        c.out.array(0);
      } else {
        c.out.nil();
      }
      return;
    }
    StoredSet& set = v->set();
    if (!hasCount) return c.out.bulk(*randomMember(set));
    if (count < 0) {
      c.out.array((size_t)-count);
      for (int64_t j = 0; j < -count; j++) c.out.bulk(*randomMember(set));
      return;
    }
    // selection sampling: each member is selected with the same probability
    size_t open = count > (int64_t)set.size() ? set.size() : (size_t)count;
    size_t remaining = set.size();
    c.out.array(open);
    for (auto it = set.begin(); open > 0; ++it, remaining--) {
      if (randomNumber(remaining) < open) {
        c.out.bulk(*it);
        open--;
      }
    }
  }

  void cmdSMove(Context& c) {
    StoredValue *source, *target;
    if (!find(c, c.a[1], RedisType::Set, source)) return;
    if (source == nullptr) return c.out.integer(0);
    if (!find(c, c.a[2], RedisType::Set, target)) return;
    if (!contains(source, c.a[3])) return c.out.integer(0);
    if (source != target) {
      if (target == nullptr) target = &create(c.a[2], RedisType::Set);
      source->set().erase(c.a[3]);
      target->set().insert(c.a[3]);
      keyChanged(c.a[2]);
      updated(c.a[1], *source);
    }
    c.out.integer(1);
  }

  /// SINTER, SUNION, SDIFF, SINTERSTORE, SUNIONSTORE, SDIFFSTORE
  void cmdSetOperation(Context& c) {
    char op = (char)tolower((unsigned char)c.a[0][1]);  // i, u or d
    bool store = c.a[0].size() > 6;
    size_t first = store ? 2 : 1;
    // check the types first, because the errors must have no side effects
    StoredValue* v;
    for (size_t j = first; j < c.a.size(); j++) {
      if (!find(c, c.a[j], RedisType::Set, v)) return;
    }
    StoredSet result;
    for (size_t j = first; j < c.a.size(); j++) {
      v = find(c.a[j]);
      if (j == first || op == 'u') {
        if (v != nullptr) result.insert(v->set().begin(), v->set().end());
        continue;
      }
      for (auto it = result.begin(); it != result.end();) {
        if (contains(v, *it) == (op == 'i')) {
          ++it;
        } else {
          it = result.erase(it);
        }
      }
    }
    if (!store) return writeAll(c, result);
    c.out.integer((int64_t)result.size());
    if (result.empty()) {
      remove(c.a[1]);
    } else {
      create(c.a[1], RedisType::Set).set().swap(result);
      keyChanged(c.a[1]);
    }
  }

  /// Provides all members at once, like the official server for small sets
  void cmdSScan(Context& c) {
    ScanOptions opt;
    if (!parseScan(c, 2, opt)) return;
    StoredValue* v;
    if (!find(c, c.a[1], RedisType::Set, v)) return;
    size_t count = 0;
    if (v != nullptr) {
      for (const StoredString& member : v->set()) {
        if (opt.isMatch(member)) count++;
      }
    }
    c.out.array(2);
    c.out.bulk("0");
    c.out.array(count);
    if (v == nullptr) return;
    for (const StoredString& member : v->set()) {
      if (opt.isMatch(member)) c.out.bulk(member);
    }
  }
};

}  // namespace tinyredis
