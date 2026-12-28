// No class and no constant string of Objective-C here: they would load Foundation at the start of each program.
#include "outside.hpp"

#include "../base/apple.h"
#include "../base/files.hpp"
#include "../base/json.hpp"

#include <mutex>

namespace cex {
namespace {

constexpr size_t kMaxBody = 4 << 20;

struct State {
    std::mutex              lock;
    Fn<void(std::string)>   reply;
};

// The body is in a file, so a large answer does not fill the memory.
std::string make_reply(NSURL * file, NSURLResponse * response, NSError * error) {
    const auto   body = file ? read_file(file.fileSystemRepresentation, kMaxBody) : fail("no answer");
    json::Writer w;
    w.open();
    if (!body || ![response isKindOfClass:NSHTTPURLResponse.class]) return w("error", error ? str(error) : "fetch response exceeded 4 MiB limit").close().text();
    const auto * http = static_cast<NSHTTPURLResponse *>(response);
    w("status", static_cast<int64_t>(http.statusCode))("statusText", str([NSHTTPURLResponse localizedStringForStatusCode:http.statusCode]));
    w("url", str(http.URL.absoluteString))("body", repair_utf8(*body)).open("headers", '[');
    for (NSString * name in http.allHeaderFields) w.open('[').item(str(name)).item(str([http.allHeaderFields[name] description])).close();
    return w.close().close().text();
}

}  // namespace

Work fetch(const std::string & text, Fn<void(std::string)> reply) {
    const auto request = json::parse(text).value_or(json::Value{});
    auto *     url     = [NSURL URLWithString:ns(request.str("url"))];
    if (const auto scheme = lower_ascii(str(url.scheme)); scheme != "http" && scheme != "https") {
        reply(R"({"error":"fetch only supports http and https URLs"})");
        return Work(nullptr);
    }
    auto * r     = [NSMutableURLRequest requestWithURL:url cachePolicy:NSURLRequestReloadIgnoringLocalCacheData timeoutInterval:15];
    r.HTTPMethod = ns(request.str("method", "GET"));
    for (const auto & header : request.list("headers"))
        if (const auto * pair = header.array(); pair && pair->size() == 2 && (*pair)[0].string() && (*pair)[1].string()) [r setValue:ns(*(*pair)[1].string()) forHTTPHeaderField:ns(*(*pair)[0].string())];
    if (const auto * body = request.find("body"); body && body->string()) r.HTTPBody = [NSData dataWithBytes:body->string()->data() length:body->string()->size()];

    auto * configuration                     = NSURLSessionConfiguration.ephemeralSessionConfiguration;
    configuration.timeoutIntervalForResource = 30;
    auto * session = [NSURLSession sessionWithConfiguration:configuration];
    auto   state   = std::make_shared<State>();
    state->reply   = std::move(reply);
    [[session downloadTaskWithRequest:r
                    completionHandler:^(NSURL * file, NSURLResponse * response, NSError * error) {
                        auto                   answer = make_reply(file, response, error);
                        const std::scoped_lock _(state->lock);
                        if (state->reply) state->reply(std::move(answer));
                    }] resume];
    [session finishTasksAndInvalidate];
    return Work([state, session] {
        {
            const std::scoped_lock _(state->lock);
            state->reply = nullptr;
        }
        [session invalidateAndCancel];
    });
}

}  // namespace cex
