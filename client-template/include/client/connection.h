#pragma once

#include "base_types.h"

#include <cpr/cpr.h>
#include <ixwebsocket/IXWebSocket.h>
#include <string>

namespace miningbots::client {

class Connection {
public:
  Connection() = delete;
  Connection(bool security, std::string hostname, int port, std::string end_point,
             ix::OnMessageCallback ws_callback);
  ~Connection();
  ix::WebSocketSendInfo
  sendWSText(std::string const &text,
             const ix::OnProgressCallback &onProgressCallback = nullptr);
  cpr::Response sendGet(cpr::Url &&url, cpr::Parameters &&parameters);

  // Force a fresh websocket session. The server can go SILENT (stop sending
  // updates) without ever sending a Close frame, so ix-websocket's built-in
  // auto-reconnect never fires. A watchdog calls this after N seconds of silence
  // — stop() then start() tears down the dead socket and reconnects, and the
  // Open handler re-subscribes (the server keeps no subscription across sessions).
  void Reconnect();

private:
  std::string hostname_;
  int port_;
  ix::WebSocket websocket_;
  ix::OnMessageCallback ws_callback_;

  const Second kPingInterval = 45;
  const MilliSecond kConnectWait = 30000;
  const MilliSecond kConnectSleep = 50;
  const MilliSecond kMaxRecconectWait = 3600000;
  const MilliSecond kMinReconnectWait = 12800;
};

} // namespace miningbots::client