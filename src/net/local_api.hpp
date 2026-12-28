// The local HTTP API, for scripts and other programs on this Mac. It is off until the user turns it on.
//
//   auto api = LocalApi::start(data_path("local-api.json"), [&](ApiRequest r) { return answer_api(std::move(r), sources); });
//
// The server listens on 127.0.0.1 and takes a free port. The file `local-api.json` has the port and a new secret token, and
// only this user can read it. Each request needs the header "Authorization: Bearer TOKEN". A web page in a browser can
// reach the port, but it does not know the token, and its `Host` header does not name this Mac.
//
//   curl -H "Authorization: Bearer $TOKEN" http://127.0.0.1:$PORT/dictations?q=hello
#pragma once
#include "private_file.hpp"
#include "stream.hpp"

namespace cex {

inline constexpr int kApiVersion = 6;  // The version of Hex 4, because the same scripts work.

struct ApiRequest {
    std::string method, path, query, body;
};
struct ApiReply {
    int         status = 200;
    std::string json;
};

class LocalApi {
  public:
    using Handler = Fn<Task<ApiReply>(ApiRequest)>;
    static Result<LocalApi> start(const std::string & info_path, Handler handler);
    LocalApi(LocalApi &&) = default;
    LocalApi & operator=(LocalApi && o) noexcept { return std::swap(info_, o.info_), std::swap(stop_, o.stop_), std::swap(port_, o.port_), *this; }
    ~LocalApi() { stop_.request_stop(); }
    [[nodiscard]] uint16_t port() const { return port_; }

  private:
    LocalApi(OwnedFile info, uint16_t port) : info_(std::move(info)), port_(port) {}
    OwnedFile        info_;
    std::stop_source stop_;
    uint16_t         port_;
};

}  // namespace cex
