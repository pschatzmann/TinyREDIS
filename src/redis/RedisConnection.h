#pragma once
#include "RedisDatabase.h"
#include "RespRequestParser.h"

namespace tinyredis {

/**
 * @brief Processes the requests of a single client: the received data can be
 * provided in pieces of any size and the replies are written to a Print object.
 * @ingroup redis_internal
 */
class RedisConnection {
 public:
  RedisConnection(RedisDatabase& db, Print& out)
      : db(db), writer(out), session(writer) {}
  RedisConnection(RedisDatabase& db, Client& out)
      : db(db), writer(out), session(writer) {}
  ~RedisConnection() { end(); }

  void begin() {
    end();
    writer.reset();
    parser.reset();
    db.open(session);
    active = true;
  }

  void end() {
    if (active) db.close(session);
    parser.reset();
    active = false;
  }

  bool isActive() const { return active; }

  /// Processes the received data and sends the replies.
  /// @return false if the connection must be closed
  bool receive(const uint8_t* data, size_t len) {
    while (len > 0 && !session.close && !writer.hasFailed()) {
      size_t consumed = 0;
      auto result = parser.parse(data, len, consumed);
      data += consumed;
      len -= consumed;
      if (result == RespRequestParser::Result::Ready) {
        db.execute(session, parser.args());
        parser.reset();
      } else if (result == RespRequestParser::Result::Error) {
        StoredString error("ERR Protocol error: ");
        error += parser.error();
        writer.error(error);
        session.close = true;
      }
    }
    writer.flush();
    return !session.close && !writer.hasFailed();
  }

  /// Subscribers are only listening: they must not be closed when idle
  bool isSubscriber() const { return session.subscriptions() > 0; }

  /// The client does not accept any data any more
  bool hasFailed() const { return writer.hasFailed(); }

 protected:
  RedisDatabase& db;
  RespWriter writer;
  RedisSession session;
  RespRequestParser parser;
  bool active = false;
};

}  // namespace tinyredis
