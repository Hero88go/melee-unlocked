// SPDX-License-Identifier: GPL-2.0-or-later
// ------------------------------------------------------------------ a fake service on loopback
#ifdef _WIN32
using sock_t = SOCKET;
const sock_t kNoSocket = INVALID_SOCKET;
void close_socket(sock_t s) { closesocket(s); }
const int kSendFlags = 0;
#else
using sock_t = int;
const sock_t kNoSocket = -1;
void close_socket(sock_t s) { ::close(s); }
const int kSendFlags = MSG_NOSIGNAL;
#endif

bool readable(sock_t s, int ms) {
#ifdef _WIN32
  fd_set set;
  FD_ZERO(&set);
  FD_SET(s, &set);
  timeval tv{ms / 1000, (ms % 1000) * 1000};
  return select(0, &set, nullptr, nullptr, &tv) > 0;
#else
  pollfd p{s, POLLIN, 0};
  return poll(&p, 1, ms) > 0;
#endif
}

// One accepted connection, server side of RFC 6455.
struct Conn {
  sock_t s = kNoSocket;
  std::string in;
  Conn() = default;
  Conn(const Conn&) = delete;
  Conn& operator=(const Conn&) = delete;
  ~Conn() { drop(); }
  void drop() {
    if (s != kNoSocket) close_socket(s);
    s = kNoSocket;
  }
  bool receive(int ms) {
    if (s == kNoSocket || !readable(s, ms)) return false;
    char buffer[4096];
    const int n = (int)recv(s, buffer, sizeof buffer, 0);
    if (n <= 0) return false;
    in.append(buffer, (size_t)n);
    return true;
  }
  bool send_all(const std::string& data) {
    for (size_t off = 0; off < data.size();) {
      const int n = (int)send(s, data.data() + off, (int)(data.size() - off), kSendFlags);
      if (n <= 0) return false;
      off += (size_t)n;
    }
    return true;
  }
  bool upgrade(int ms) {
    while (in.find("\r\n\r\n") == std::string::npos)
      if (!receive(ms)) return false;
    const size_t end = in.find("\r\n\r\n");
    const std::string head = in.substr(0, end);
    in.erase(0, end + 4);
    const size_t k = head.find("Sec-WebSocket-Key: ");
    if (k == std::string::npos || head.compare(0, 4, "GET ") != 0) return false;
    const std::string key = head.substr(k + 19, head.find("\r\n", k) - (k + 19));
    return send_all("HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: " +
                    detail::websocket_accept_key(key) + "\r\n\r\n");
  }
  // A whole frame already in `in`, unmasked.
  bool take(int* opcode, std::string* payload, bool* masked) {
    if (in.size() < 2) return false;
    const uint8_t b0 = (uint8_t)in[0], b1 = (uint8_t)in[1];
    uint64_t length = b1 & 0x7F;
    size_t header = 2;
    if (length == 126) {
      if (in.size() < 4) return false;
      length = (uint64_t)(uint8_t)in[2] << 8 | (uint8_t)in[3];
      header = 4;
    } else if (length == 127) {
      if (in.size() < 10) return false;
      length = 0;
      for (int i = 2; i < 10; ++i) length = length << 8 | (uint8_t)in[(size_t)i];
      header = 10;
    }
    *masked = (b1 & 0x80) != 0;
    const size_t mask_at = header;
    if (*masked) header += 4;
    if (in.size() < header + length) return false;
    payload->assign(in, header, (size_t)length);
    if (*masked)
      for (size_t i = 0; i < payload->size(); ++i) (*payload)[i] = (char)((uint8_t)(*payload)[i] ^ (uint8_t)in[mask_at + (i & 3)]);
    *opcode = b0 & 0x0F;
    in.erase(0, header + (size_t)length);
    return true;
  }
  bool read_frame(int* opcode, std::string* payload, int ms) {
    bool masked = false;
    while (!take(opcode, payload, &masked))
      if (!receive(ms)) return false;
    if (!masked) client_sent_unmasked = true;
    return true;
  }
  // The next text message (pongs skipped); false on close or silence.
  bool read_text(std::string* text, int ms) {
    int opcode = 0;
    std::string payload;
    while (read_frame(&opcode, &payload, ms)) {
      if (opcode == 1) { *text = payload; return true; }
      if (opcode == 8) return false;
    }
    return false;
  }
  bool send_frame(int opcode, const std::string& payload) {
    std::string frame(1, (char)(0x80 | opcode));
    if (payload.size() < 126) {
      frame.push_back((char)payload.size());
    } else {
      frame.push_back((char)126);
      frame.push_back((char)(payload.size() >> 8));
      frame.push_back((char)payload.size());
    }
    return send_all(frame + payload);
  }
  bool send_text(const std::string& text) { return send_frame(1, text); }
  bool client_sent_unmasked = false;
};

class FakeService {
 public:
  FakeService() {
    listener_ = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = 0;
    bind(listener_, reinterpret_cast<const sockaddr*>(&address), sizeof address);
    listen(listener_, 4);
    socklen_t length = sizeof address;
    getsockname(listener_, reinterpret_cast<sockaddr*>(&address), &length);
    port_ = ntohs(address.sin_port);
  }
  ~FakeService() { stop(); }
  void stop() {
    if (listener_ != kNoSocket) close_socket(listener_);
    listener_ = kNoSocket;
  }
  uint16_t port() const { return port_; }
  std::string url() const { return "ws://127.0.0.1:" + std::to_string(port_) + "/v1/queue"; }
  // Accepts and upgrades one connection.
  bool accept_one(Conn* conn, int ms) {
    if (!readable(listener_, ms)) return false;
    conn->s = accept(listener_, nullptr, nullptr);
    return conn->s != kNoSocket && conn->upgrade(5000);
  }

 private:
  sock_t listener_ = kNoSocket;
  uint16_t port_ = 0;
};

