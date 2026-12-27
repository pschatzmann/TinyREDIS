#pragma once
#include "RedisHashCommands.h"

namespace tinyredis {

/// List commands
/// @ingroup redis_internal
class RedisListCommands : public RedisHashCommands {
 protected:
  static bool isLeft(const StoredString& cmd) {
    return cmd[0] == 'l' || cmd[0] == 'L';
  }

  static void push(StoredList& list, bool left, StoredString& value) {
    if (left) {
      list.push_front(std::move(value));
    } else {
      list.push_back(std::move(value));
    }
  }

  static StoredString pop(StoredList& list, bool left) {
    StoredString result = std::move(left ? list.front() : list.back());
    if (left) {
      list.pop_front();
    } else {
      list.pop_back();
    }
    return result;
  }

  /// Iterator for a valid index: starts from the closer end
  static StoredList::iterator at(StoredList& list, size_t index) {
    if (index <= list.size() / 2) {
      return std::next(list.begin(), (long)index);
    }
    return std::prev(list.end(), (long)(list.size() - index));
  }

  /// Converts negative indexes. @return false if it is out of range
  static bool toIndex(int64_t index, size_t size, size_t& result) {
    if (index < 0) index += (int64_t)size;
    if (index < 0 || index >= (int64_t)size) return false;
    result = (size_t)index;
    return true;
  }

  /// LPUSH, RPUSH, LPUSHX, RPUSHX
  void cmdPush(Context& c) {
    bool onlyExisting = c.a[0].size() == 6;
    StoredValue* v;
    if (!find(c, c.a[1], RedisType::List, v)) return;
    if (v == nullptr) {
      if (onlyExisting) return c.out.integer(0);
      v = &create(c.a[1], RedisType::List);
    }
    for (size_t j = 2; j < c.a.size(); j++) {
      push(v->list(), isLeft(c.a[0]), c.a[j]);
    }
    keyChanged(c.a[1]);
    c.out.integer((int64_t)v->list().size());
  }

  /// LPOP, RPOP
  void cmdPop(Context& c) {
    int64_t count = 1;
    bool hasCount = c.a.size() == 3;
    if (c.a.size() > 3) {
      return c.out.error(wrongArgs(isLeft(c.a[0]) ? "lpop" : "rpop"));
    }
    if (hasCount && !argCount(c, c.a[2], count)) return;
    StoredValue* v;
    if (!find(c, c.a[1], RedisType::List, v)) return;
    if (v == nullptr) {
      if (hasCount) {
        c.out.nilArray();
      } else {
        c.out.nil();
      }
      return;
    }
    if (count > (int64_t)v->list().size()) count = (int64_t)v->list().size();
    if (hasCount) c.out.array((size_t)count);
    if (count == 0) return;
    for (int64_t j = 0; j < count; j++) {
      c.out.bulk(pop(v->list(), isLeft(c.a[0])));
    }
    updated(c.a[1], *v);
  }

  void cmdLLen(Context& c) {
    StoredValue* v;
    if (!find(c, c.a[1], RedisType::List, v)) return;
    c.out.integer(v == nullptr ? 0 : (int64_t)v->list().size());
  }

  void cmdLRange(Context& c) {
    int64_t start, stop;
    if (!argInt(c, c.a[2], start) || !argInt(c, c.a[3], stop)) return;
    StoredValue* v;
    if (!find(c, c.a[1], RedisType::List, v)) return;
    size_t from, to;
    if (v == nullptr || !toRange(start, stop, v->list().size(), from, to)) {
      return c.out.array(0);
    }
    c.out.array(to - from);
    auto it = at(v->list(), from);
    for (size_t j = from; j < to; j++, ++it) c.out.bulk(*it);
  }

  void cmdLIndex(Context& c) {
    int64_t index;
    size_t pos;
    StoredValue* v;
    if (!find(c, c.a[1], RedisType::List, v)) return;
    if (v == nullptr) return c.out.nil();
    if (!argInt(c, c.a[2], index)) return;
    if (!toIndex(index, v->list().size(), pos)) return c.out.nil();
    c.out.bulk(*at(v->list(), pos));
  }

  void cmdLSet(Context& c) {
    int64_t index;
    size_t pos;
    StoredValue* v;
    if (!find(c, c.a[1], RedisType::List, v)) return;
    if (v == nullptr) return c.out.error(errors::kNoKey);
    if (!argInt(c, c.a[2], index)) return;
    if (!toIndex(index, v->list().size(), pos)) {
      return c.out.error("ERR index out of range");
    }
    *at(v->list(), pos) = std::move(c.a[3]);
    keyChanged(c.a[1]);
    c.out.status("OK");
  }

  void cmdLRem(Context& c) {
    int64_t limit;
    if (!argInt(c, c.a[2], limit)) return;
    StoredValue* v;
    if (!find(c, c.a[1], RedisType::List, v)) return;
    if (v == nullptr) return c.out.integer(0);
    StoredList& list = v->list();
    int64_t removed = 0;
    if (limit >= 0) {
      for (auto it = list.begin();
           it != list.end() && (limit == 0 || removed < limit);) {
        if (*it == c.a[3]) {
          it = list.erase(it);
          removed++;
        } else {
          ++it;
        }
      }
    } else {
      // from the end to the beginning
      for (auto it = list.end(); it != list.begin() && removed > limit;) {
        --it;
        if (*it == c.a[3]) {
          it = list.erase(it);
          removed--;
        }
      }
      removed = -removed;
    }
    if (removed > 0) updated(c.a[1], *v);
    c.out.integer(removed);
  }

  void cmdLTrim(Context& c) {
    int64_t start, stop;
    if (!argInt(c, c.a[2], start) || !argInt(c, c.a[3], stop)) return;
    StoredValue* v;
    if (!find(c, c.a[1], RedisType::List, v)) return;
    if (v != nullptr) {
      StoredList& list = v->list();
      size_t from, to;
      if (toRange(start, stop, list.size(), from, to)) {
        list.erase(at(list, to), list.end());
        list.erase(list.begin(), at(list, from));
      } else {
        list.clear();
      }
      updated(c.a[1], *v);
    }
    c.out.status("OK");
  }

  void cmdLInsert(Context& c) {
    bool after = is(c.a[2], "after");
    if (!after && !is(c.a[2], "before")) return c.out.error(errors::kSyntax);
    StoredValue* v;
    if (!find(c, c.a[1], RedisType::List, v)) return;
    if (v == nullptr) return c.out.integer(0);
    StoredList& list = v->list();
    for (auto it = list.begin(); it != list.end(); ++it) {
      if (*it != c.a[3]) continue;
      if (after) ++it;
      list.insert(it, std::move(c.a[4]));
      keyChanged(c.a[1]);
      return c.out.integer((int64_t)list.size());
    }
    c.out.integer(-1);
  }

  /// LMOVE source destination LEFT|RIGHT LEFT|RIGHT, RPOPLPUSH
  void cmdLMove(Context& c) {
    bool fromLeft = false, toLeft = true;
    if (c.a.size() == 5) {
      fromLeft = is(c.a[3], "left");
      toLeft = is(c.a[4], "left");
      if ((!fromLeft && !is(c.a[3], "right")) ||
          (!toLeft && !is(c.a[4], "right"))) {
        return c.out.error(errors::kSyntax);
      }
    }
    StoredValue *source, *target;
    if (!find(c, c.a[1], RedisType::List, source)) return;
    if (source == nullptr) return c.out.nil();
    if (!find(c, c.a[2], RedisType::List, target)) return;
    if (target == nullptr) target = &create(c.a[2], RedisType::List);
    StoredString value = pop(source->list(), fromLeft);
    c.out.bulk(value);
    push(target->list(), toLeft, value);
    keyChanged(c.a[2]);
    updated(c.a[1], *source);
  }
};

}  // namespace tinyredis
