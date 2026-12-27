#pragma once
#include "RedisConverter.h"

namespace tinyredis {

/**
 * @brief Sends values to all devices which are listening at the moment
 * (publish / subscribe): the values are not stored.
 *
 * A connection which is used to receive messages can not execute any other
 * commands, so use a separate RedisClient for this. It can be shared by multiple
 * topics.
 * @ingroup redis_collections
 */
template <typename T>
class RedisTopic {
 public:
  /// Function which is called for each received value
  using Callback = std::function<void(const T& value)>;

  RedisTopic(RedisClient& client, const RedisArg& channel)
      : client(client), name(channel.data(), channel.size()) {}

  /// Name of the channel
  const std::string& channel() const { return name; }

  /// Sends a value. @return number of receivers or -1 if there was an error
  int publish(const T& value) {
    return (int)client.publish(name, RedisConverter<T>::toRedis(value)).toInt(-1);
  }

  /// Defines the function which is called for the received values. Values which
  /// can not be converted are ignored
  /// @return false if there was an error: doLoop() is trying it again
  bool subscribe(Callback callback) {
    client.listeners[name] = [callback](const std::string&, const std::string& text) {
      T value = T();
      if (RedisConverter<T>::fromRedis(text, value)) callback(value);
    };
    return client.subscribe(name);
  }

  /// Does not receive any further values
  bool unsubscribe() {
    client.listeners.erase(name);
    return client.unsubscribe(name);
  }

  /// Receives the values of all topics which are using the same client: call it
  /// repeatedly in your loop(). It subscribes again if the connection was lost
  /// @return false if there is no connection
  bool doLoop() { return client.processListeners(); }

 protected:
  RedisClient& client;
  std::string name;
};

}  // namespace tinyredis
