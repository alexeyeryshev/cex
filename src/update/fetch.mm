#include "fetch.hpp"

#include "../base/apple.h"
#include "../base/log.hpp"

// Collects the answer. The session calls one function after the other, on a thread of its own.
@interface CexFetch : NSObject <NSURLSessionDataDelegate> {
  @public
    size_t                                 max_bytes;
    int                                    redirects;
    std::string                            body;
    cex::Later<std::optional<std::string>> done;
}
@end
@implementation CexFetch
- (void)URLSession:(NSURLSession *)session
                          task:(NSURLSessionTask *)task
    willPerformHTTPRedirection:(NSHTTPURLResponse *)response
                    newRequest:(NSURLRequest *)next
             completionHandler:(void (^)(NSURLRequest *))answer {
    const bool https = [task.originalRequest.URL.scheme isEqualToString:@"https"] && [next.URL.scheme isEqualToString:@"https"];
    answer(https && ++redirects <= 5 ? next : nil);  // Without a next request, the answer is the redirect itself, and that is not 200.
}
- (void)URLSession:(NSURLSession *)session
              dataTask:(NSURLSessionDataTask *)task
    didReceiveResponse:(NSURLResponse *)response
     completionHandler:(void (^)(NSURLSessionResponseDisposition))answer {
    const auto status = static_cast<NSHTTPURLResponse *>(response).statusCode;
    const bool fits   = response.expectedContentLength <= static_cast<int64_t>(max_bytes);
    if (status != 200 || !fits) cex::log("update: the server answered {}, {} bytes", status, response.expectedContentLength);
    answer(status == 200 && fits ? NSURLSessionResponseAllow : NSURLSessionResponseCancel);
}
- (void)URLSession:(NSURLSession *)session dataTask:(NSURLSessionDataTask *)task didReceiveData:(NSData *)data {
    if (data.length > max_bytes - body.size()) return [task cancel];
    [data enumerateByteRangesUsingBlock:^(const void * bytes, NSRange range, BOOL *) { self->body.append(static_cast<const char *>(bytes), range.length); }];
}
- (void)URLSession:(NSURLSession *)session task:(NSURLSessionTask *)task didCompleteWithError:(NSError *)error {
    if (error) cex::log("update: {}", cex::str(error));
    done.send(error ? std::nullopt : std::optional(std::move(body)));
}
@end

namespace cex {

Task<std::optional<std::string>> fetch(FetchRequest r, std::stop_token stop) {
    NSURL * url = [NSURL URLWithString:ns(r.url)];
    if (![url.scheme isEqualToString:@"https"] && !(r.loopback && [url.scheme isEqualToString:@"http"])) co_return std::nullopt;
    NSURLSessionConfiguration * config = NSURLSessionConfiguration.ephemeralSessionConfiguration;
    config.timeoutIntervalForResource  = static_cast<double>(r.time.count());
    config.requestCachePolicy          = NSURLRequestReloadIgnoringLocalCacheData;
    config.HTTPAdditionalHeaders       = @{ @"User-Agent" : ns(r.agent) };
    CexFetch * receiver                = [CexFetch new];
    receiver->max_bytes                = r.max_bytes;
    NSURLSession *           session   = [NSURLSession sessionWithConfiguration:config delegate:receiver delegateQueue:nil];
    NSURLSessionDataTask *   task      = [session dataTaskWithURL:url];
    const std::stop_callback cancel(stop, [task] { [task cancel]; });
    [task resume];
    [session finishTasksAndInvalidate];
    co_return co_await receiver->done;
}

}  // namespace cex
