// Network.framework transport for the shared MU matchmaking worker.
// SPDX-License-Identifier: GPL-2.0-or-later
class Transport {
  struct Completion {
    dispatch_semaphore_t ready = dispatch_semaphore_create(0);
    bool success = false;
    std::vector<uint8_t> bytes;

    Io wait(Clock::time_point deadline, const std::atomic<bool>* cancel) {
      while (Clock::now() < deadline) {
        if (cancel && cancel->load()) return Io::Cancelled;
        auto remaining = std::chrono::duration_cast<std::chrono::nanoseconds>(deadline - Clock::now());
        auto interval = std::min<int64_t>(remaining.count(), 100 * NSEC_PER_MSEC);
        if (dispatch_semaphore_wait(ready, dispatch_time(DISPATCH_TIME_NOW, interval)) == 0)
          return success ? Io::Ok : Io::Error;
      }
      return Io::Timeout;
    }
  };
  nw_connection_t connection_ = nullptr;
  std::shared_ptr<Completion> pending_;

 public:
  Transport() = default;
  Transport(const Transport&) = delete;
  Transport& operator=(const Transport&) = delete;
  ~Transport() { close(); }

  Io open(const Url& url, const std::atomic<bool>& cancel, std::string* error) {
    close();
    nw_endpoint_t endpoint = nw_endpoint_create_host(url.host.c_str(), std::to_string(url.port).c_str());
    nw_parameters_t parameters = nw_parameters_create_secure_tcp(
        url.secure ? NW_PARAMETERS_DEFAULT_CONFIGURATION : NW_PARAMETERS_DISABLE_PROTOCOL,
        NW_PARAMETERS_DEFAULT_CONFIGURATION);
    auto stack = nw_parameters_copy_default_protocol_stack(parameters);
    nw_ip_options_set_version(nw_protocol_stack_copy_internet_protocol(stack), nw_ip_version_4);
    connection_ = nw_connection_create(endpoint, parameters);
    if (!connection_) { *error = "Unable to start network connection"; return Io::Error; }
    auto result = std::make_shared<Completion>();
    nw_connection_set_queue(connection_, dispatch_queue_create("org.meleeunlocked.slippi", DISPATCH_QUEUE_SERIAL));
    __block bool finished = false;
    nw_connection_set_state_changed_handler(connection_, ^(nw_connection_state_t state, nw_error_t) {
      if (finished || (state != nw_connection_state_ready && state != nw_connection_state_failed &&
                       state != nw_connection_state_cancelled)) return;
      finished = true;
      result->success = state == nw_connection_state_ready;
      dispatch_semaphore_signal(result->ready);
    });
    nw_connection_start(connection_);
    auto status = result->wait(Clock::now()+kConnectTimeout, &cancel);
    if (status != Io::Ok) *error = "Could not connect to " + url.host;
    return status;
  }

  Io read(std::vector<uint8_t>& out, Clock::time_point deadline, const std::atomic<bool>* cancel) {
    if (!connection_) return Io::Error;
    // A poll timeout leaves the receive outstanding for the next poll.
    if (!pending_) {
      auto result = pending_ = std::make_shared<Completion>();
      nw_connection_receive(connection_, 1, 16384, ^(dispatch_data_t content,
                              nw_content_context_t, bool, nw_error_t) {
        if (content) {
          dispatch_data_apply(content, ^bool(dispatch_data_t, size_t, const void* data, size_t size) {
            auto bytes = static_cast<const uint8_t*>(data);
            result->bytes.insert(result->bytes.end(), bytes, bytes+size);
            return true;
          });
        }
        result->success = !result->bytes.empty();
        dispatch_semaphore_signal(result->ready);
      });
    }
    auto status = pending_->wait(deadline, cancel);
    if (status == Io::Ok) out.insert(out.end(), pending_->bytes.begin(), pending_->bytes.end());
    if (status != Io::Timeout) pending_.reset();
    return status;
  }

  bool write(const uint8_t* data, size_t size) {
    if (!connection_) return false;
    auto result = std::make_shared<Completion>();
    auto copy = dispatch_data_create(data, size, nullptr, DISPATCH_DATA_DESTRUCTOR_DEFAULT);
    nw_connection_send(connection_, copy, NW_CONNECTION_DEFAULT_MESSAGE_CONTEXT, true, ^(nw_error_t error) {
      result->success = !error;
      dispatch_semaphore_signal(result->ready);
    });
    return result->wait(Clock::now()+kWriteTimeout, nullptr) == Io::Ok;
  }

  void close() {
    if (connection_) nw_connection_cancel(connection_);
    connection_ = nullptr;
    pending_.reset();
  }
};
