#pragma once
#include "RedisSetCommands.h"

namespace tinyredis {

/// Sorted set commands
/// @ingroup redis_internal
class RedisZSetCommands : public RedisSetCommands {
 protected:
  /// Options of the ZADD command
  struct ZAddOptions {
    bool nx = false, xx = false, gt = false, lt = false;
    bool ch = false, incr = false;
  };

  enum class ZAddResult { Skipped, Unchanged, Updated, Added, NotANumber };

  /// Adds or updates a member: the score is updated with the new score
  static ZAddResult addMember(StoredZSet& zset, const ZAddOptions& opt,
                              double& score, const StoredString& member) {
    int pos = zset.find(member);
    if (pos < 0) {
      if (opt.xx) return ZAddResult::Skipped;
      zset.insert(score, member);
      return ZAddResult::Added;
    }
    if (opt.nx) return ZAddResult::Skipped;
    double current = zset[(size_t)pos].score;
    if (opt.incr) score += current;
    if (isnan(score)) return ZAddResult::NotANumber;
    if ((opt.gt && score <= current) || (opt.lt && score >= current)) {
      return ZAddResult::Skipped;
    }
    if (score == current) return ZAddResult::Unchanged;
    zset.erase((size_t)pos, (size_t)pos + 1);
    zset.insert(score, member);
    return ZAddResult::Updated;
  }

  void cmdZAdd(Context& c) {
    ZAddOptions opt;
    size_t pos = 2;
    for (; pos < c.a.size(); pos++) {
      if (is(c.a[pos], "nx")) opt.nx = true;
      else if (is(c.a[pos], "xx")) opt.xx = true;
      else if (is(c.a[pos], "gt")) opt.gt = true;
      else if (is(c.a[pos], "lt")) opt.lt = true;
      else if (is(c.a[pos], "ch")) opt.ch = true;
      else if (is(c.a[pos], "incr")) opt.incr = true;
      else break;
    }
    size_t open = c.a.size() - pos;
    if (open == 0 || open % 2 != 0) return c.out.error(errors::kSyntax);
    if (opt.nx && opt.xx) {
      return c.out.error(
          "ERR XX and NX options at the same time are not compatible");
    }
    if ((opt.gt && opt.lt) || (opt.nx && (opt.gt || opt.lt))) {
      return c.out.error(
          "ERR GT, LT, and/or NX options at the same time are not compatible");
    }
    if (opt.incr && open > 2) {
      return c.out.error(
          "ERR INCR option supports a single increment-element pair");
    }
    // errors must not have any side effects: so we validate all scores first
    double score;
    for (size_t j = pos; j < c.a.size(); j += 2) {
      if (!argDouble(c, c.a[j], score)) return;
    }
    zadd(c, opt, pos);
  }

  void cmdZIncrBy(Context& c) {
    ZAddOptions opt;
    opt.incr = true;
    double score;
    if (argDouble(c, c.a[2], score)) zadd(c, opt, 2);
  }

  void cmdZRem(Context& c) {
    StoredValue* v;
    if (!find(c, c.a[1], RedisType::ZSet, v)) return;
    if (v == nullptr) return c.out.integer(0);
    int64_t count = 0;
    for (size_t j = 2; j < c.a.size(); j++) {
      int pos = v->zset().find(c.a[j]);
      if (pos < 0) continue;
      v->zset().erase((size_t)pos, (size_t)pos + 1);
      count++;
    }
    if (count > 0) updated(c.a[1], *v);
    c.out.integer(count);
  }

  void writeScore(Context& c, StoredValue* v, const StoredString& member) {
    int pos = v == nullptr ? -1 : v->zset().find(member);
    if (pos < 0) {
      c.out.nil();
    } else {
      c.out.bulkDouble(v->zset()[(size_t)pos].score);
    }
  }

  void cmdZScore(Context& c) {
    StoredValue* v;
    if (find(c, c.a[1], RedisType::ZSet, v)) writeScore(c, v, c.a[2]);
  }

  void cmdZMScore(Context& c) {
    StoredValue* v;
    if (!find(c, c.a[1], RedisType::ZSet, v)) return;
    c.out.array(c.a.size() - 2);
    for (size_t j = 2; j < c.a.size(); j++) writeScore(c, v, c.a[j]);
  }

  void cmdZCard(Context& c) {
    StoredValue* v;
    if (!find(c, c.a[1], RedisType::ZSet, v)) return;
    c.out.integer(v == nullptr ? 0 : (int64_t)v->zset().size());
  }

  /// ZRANK, ZREVRANK
  void cmdZRank(Context& c) {
    StoredValue* v;
    if (!find(c, c.a[1], RedisType::ZSet, v)) return;
    int pos = v == nullptr ? -1 : v->zset().find(c.a[2]);
    if (pos < 0) return c.out.nil();
    bool reverse = is(c.a[0], "zrevrank");
    c.out.integer(reverse ? (int64_t)v->zset().size() - 1 - pos : pos);
  }

  /// Range of scores with inclusive or exclusive limits
  struct ScoreRange {
    double min = 0, max = 0;
    bool minExclusive = false, maxExclusive = false;

    /// Provides the selected items: from (inclusive) - to (exclusive)
    void select(const StoredZSet& zset, size_t& from, size_t& to) const {
      from = zset.lowerBound(min, minExclusive);
      to = zset.lowerBound(max, !maxExclusive);
      if (to < from) to = from;
    }
  };

  bool parseLimit(const StoredString& arg, double& value, bool& exclusive) {
    exclusive = !arg.empty() && arg[0] == '(';
    if (exclusive && arg.size() == 1) {  // same as (0
      value = 0;
      return true;
    }
    return RedisUtil::parseDouble(arg.c_str() + (exclusive ? 1 : 0),
                                  arg.size() - (exclusive ? 1 : 0), value);
  }

  bool parseRange(Context& c, const StoredString& min, const StoredString& max,
                  ScoreRange& range) {
    if (parseLimit(min, range.min, range.minExclusive) &&
        parseLimit(max, range.max, range.maxExclusive)) {
      return true;
    }
    c.out.error("ERR min or max is not a float");
    return false;
  }

  void cmdZCount(Context& c) {
    ScoreRange range;
    if (!parseRange(c, c.a[2], c.a[3], range)) return;
    StoredValue* v;
    if (!find(c, c.a[1], RedisType::ZSet, v)) return;
    size_t from = 0, to = 0;
    if (v != nullptr) range.select(v->zset(), from, to);
    c.out.integer((int64_t)(to - from));
  }

  /// ZRANGE, ZREVRANGE, ZRANGEBYSCORE, ZREVRANGEBYSCORE
  void cmdZRange(Context& c) {
    bool generic = is(c.a[0], "zrange");
    bool reverse = is(c.a[0], "zrevrange") || is(c.a[0], "zrevrangebyscore");
    bool byScore = c.a[0].size() > 9;
    bool withScores = false, hasLimit = false;
    int64_t offset = 0, limit = -1;
    for (size_t j = 4; j < c.a.size(); j++) {
      if (is(c.a[j], "withscores")) {
        withScores = true;
      } else if (is(c.a[j], "limit") && j + 2 < c.a.size()) {
        if (!argInt(c, c.a[j + 1], offset) || !argInt(c, c.a[j + 2], limit)) {
          return;
        }
        hasLimit = true;
        j += 2;
      } else if (generic && is(c.a[j], "rev")) {
        reverse = true;
      } else if (generic && is(c.a[j], "byscore")) {
        byScore = true;
      } else {
        return c.out.error(errors::kSyntax);
      }
    }
    if (hasLimit && !byScore) {
      return c.out.error(
          "ERR syntax error, LIMIT is only supported in combination with "
          "either BYSCORE or BYLEX");
    }
    ScoreRange range;
    int64_t start = 0, stop = 0;
    if (byScore) {
      // reverse ranges start with the max
      if (!parseRange(c, c.a[reverse ? 3 : 2], c.a[reverse ? 2 : 3], range)) {
        return;
      }
    } else if (!argInt(c, c.a[2], start) || !argInt(c, c.a[3], stop)) {
      return;
    }
    StoredValue* v;
    if (!find(c, c.a[1], RedisType::ZSet, v)) return;
    if (v == nullptr) return c.out.array(0);
    const StoredZSet& zset = v->zset();
    size_t from = 0, to = 0;
    if (byScore) {
      range.select(zset, from, to);
      // convert the index to the output order
      if (reverse) {
        size_t tmp = from;
        from = zset.size() - to;
        to = zset.size() - tmp;
      }
      if (offset < 0 || offset > (int64_t)(to - from)) {
        from = to;
      } else {
        from += (size_t)offset;
      }
      if (limit >= 0 && limit < (int64_t)(to - from)) to = from + (size_t)limit;
    } else if (!toRange(start, stop, zset.size(), from, to)) {
      from = to = 0;
    }
    c.out.array((to - from) * (withScores ? 2 : 1));
    for (size_t j = from; j < to; j++) {
      writeItem(c, zset[reverse ? zset.size() - 1 - j : j], withScores);
    }
  }

  /// ZREMRANGEBYRANK, ZREMRANGEBYSCORE
  void cmdZRemRange(Context& c) {
    bool byScore = is(c.a[0], "zremrangebyscore");
    ScoreRange range;
    int64_t start = 0, stop = 0;
    if (byScore) {
      if (!parseRange(c, c.a[2], c.a[3], range)) return;
    } else if (!argInt(c, c.a[2], start) || !argInt(c, c.a[3], stop)) {
      return;
    }
    StoredValue* v;
    if (!find(c, c.a[1], RedisType::ZSet, v)) return;
    size_t from = 0, to = 0;
    if (v != nullptr) {
      if (byScore) {
        range.select(v->zset(), from, to);
      } else if (!toRange(start, stop, v->zset().size(), from, to)) {
        from = to = 0;
      }
      if (to > from) {
        v->zset().erase(from, to);
        updated(c.a[1], *v);
      }
    }
    c.out.integer((int64_t)(to - from));
  }

  /// ZPOPMIN, ZPOPMAX
  void cmdZPop(Context& c) {
    bool isMax = is(c.a[0], "zpopmax");
    int64_t count = 1;
    if (c.a.size() > 3) return c.out.error(errors::kSyntax);
    if (c.a.size() == 3 && !argCount(c, c.a[2], count)) return;
    StoredValue* v;
    if (!find(c, c.a[1], RedisType::ZSet, v)) return;
    if (v == nullptr || count == 0) return c.out.array(0);
    StoredZSet& zset = v->zset();
    size_t size = zset.size();
    size_t n = count > (int64_t)size ? size : (size_t)count;
    c.out.array(n * 2);
    for (size_t j = 0; j < n; j++) {
      writeItem(c, zset[isMax ? size - 1 - j : j], true);
    }
    if (isMax) {
      zset.erase(size - n, size);
    } else {
      zset.erase(0, n);
    }
    updated(c.a[1], *v);
  }

  /// Provides all members at once, like the official server for small sets
  void cmdZScan(Context& c) {
    ScanOptions opt;
    if (!parseScan(c, 2, opt)) return;
    StoredValue* v;
    if (!find(c, c.a[1], RedisType::ZSet, v)) return;
    size_t size = v == nullptr ? 0 : v->zset().size();
    size_t count = 0;
    for (size_t j = 0; j < size; j++) {
      if (opt.isMatch(v->zset()[j].member)) count++;
    }
    c.out.array(2);
    c.out.bulk("0");
    c.out.array(count * 2);
    for (size_t j = 0; j < size; j++) {
      const StoredZSet::Item& item = v->zset()[j];
      if (opt.isMatch(item.member)) writeItem(c, item, true);
    }
  }

 private:
  static void writeItem(Context& c, const StoredZSet::Item& item,
                        bool withScore) {
    c.out.bulk(item.member);
    if (withScore) c.out.bulkDouble(item.score);
  }

  /// Adds the score/member pairs starting from pos
  void zadd(Context& c, const ZAddOptions& opt, size_t pos) {
    StoredValue* v;
    if (!find(c, c.a[1], RedisType::ZSet, v)) return;
    if (v == nullptr) {
      if (opt.xx) {
        if (opt.incr) {
          c.out.nil();
        } else {
          c.out.integer(0);
        }
        return;
      }
      v = &create(c.a[1], RedisType::ZSet);
    }
    int64_t added = 0, changed = 0;
    double score = 0;
    ZAddResult result = ZAddResult::Skipped;
    for (size_t j = pos; j < c.a.size(); j += 2) {
      toDouble(c.a[j], score);
      result = addMember(v->zset(), opt, score, c.a[j + 1]);
      if (result == ZAddResult::Added) added++;
      if (result == ZAddResult::Updated) changed++;
    }
    if (added + changed > 0) keyChanged(c.a[1]);
    if (result == ZAddResult::NotANumber) {
      c.out.error("ERR resulting score is not a number (NaN)");
    } else if (!opt.incr) {
      c.out.integer(opt.ch ? added + changed : added);
    } else if (result == ZAddResult::Skipped) {
      c.out.nil();
    } else {
      c.out.bulkDouble(score);
    }
  }
};

}  // namespace tinyredis
