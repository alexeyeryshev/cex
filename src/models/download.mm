#include "download.hpp"

#include "../base/apple.h"
#include "../base/async.hpp"
#include "../base/files.hpp"

#include <fcntl.h>
#include <spawn.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>

extern "C" char ** environ;

namespace cex {
using Phase = Download::Phase;

std::string progress_label(const Download & d) {
    switch (d.phase) {
        case Phase::waiting:   return "Waiting…";
        case Phase::checking:  return "Verifying…";
        case Phase::unpacking: return "Installing…";
        case Phase::failed:    return "Download failed";
        case Phase::running:   break;
    }
    return std::format("Downloading {}%", d.total ? std::min(d.done, d.total) * 100 / d.total : 0);
}

namespace {

const std::unexpected<Error> kStopped{ Error{ "cancelled" } };

bool allowed(NSURL * url, bool loopback) {
    if (!url.host.length || url.user.length || url.password.length) return false;
    NSString * scheme = url.scheme.lowercaseString;
    return [scheme isEqualToString:@"https"] || (loopback && [scheme isEqualToString:@"http"] && [url.host isEqualToString:@"127.0.0.1"]);
}

// Counts also the space of files that macOS can delete, such as caches.
uint64_t free_space(const std::string & folder) {
    NSURLResourceKey key = NSURLVolumeAvailableCapacityForImportantUsageKey;
    NSNumber *       n   = [ns_url(folder) resourceValuesForKeys:@[ key ] error:nil][key];
    return n ? n.unsignedLongLongValue : UINT64_MAX;
}

// Runs a program without a shell, and waits for its end.
bool run_program(std::vector<const char *> words) {
    words.push_back(nullptr);
    pid_t pid = 0;
    if (::posix_spawn(&pid, words[0], nullptr, nullptr, const_cast<char **>(words.data()), environ) != 0) return false;
    int status = -1;
    while (::waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
    return WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

// Only files and folders, and not more than the clean-up model needs.
bool is_safe(const std::string & folder, int depth, int & entries, int64_t & bytes) {
    return std::ranges::all_of(list_folder(folder), [&](const FileInfo & f) {
        if (f.link || ++entries > 64 || (!f.folder && (bytes += f.size) > (64 << 20))) return false;
        return !f.folder || (depth < 16 && is_safe(folder + "/" + f.name, depth + 1, entries, bytes));
    });
}

// Unpacks the archive next to the old version, checks the files, and then exchanges both folders.
Result<> unpack(const std::string & archive, const std::string & target, const std::string & sha256) {
    const std::string name = file_name(target), staging = folder_of(target) + "/." + name + ".unpacking", fresh = staging + "/" + name;
    (void) remove_tree(staging);
    const Defer clean([&] { (void) remove_tree(staging); });
    if (!make_folders(staging)) return fail("Could not create cleanup staging directory");
    if (!run_program({ "/usr/bin/ditto", "-x", "-k", "--", archive.c_str(), staging.c_str() })) return fail("Could not unpack cleanup archive");
    const auto top     = list_folder(staging);
    int        entries = 0;
    int64_t    bytes   = 0;
    if (top.size() != 1 || top[0].name != name || !top[0].folder) return fail("Unexpected cleanup archive layout");
    if (!is_safe(fresh, 0, entries, bytes)) return fail("Cleanup archive failed safety check");
    if (!file_exists(fresh + "/runtime.json") || !file_exists(fresh + "/tokenizer.json")) return fail("Cleanup archive missing required files");
    if (!write_file(fresh + "/.pin", sha256, 0644)) return fail("Could not write cleanup pin");
    const auto old = file_info(target);
    if (::renamex_np(fresh.c_str(), target.c_str(), old ? RENAME_SWAP : RENAME_EXCL) != 0) return fail("Could not install cleanup model folder");
    return {};
}

}  // namespace

// One thread at a time uses a job: a background thread, or the thread of the session while it receives the file.
struct DownloadJob : std::enable_shared_from_this<DownloadJob> {
    const DownloadRequest     request;
    Fn<void(Phase, uint64_t)> progress;  // These two only on the main thread.
    Fn<void(Result<>)>        done;
    std::stop_source          stop;

    const std::string     target = request.folder + "/" + request.file, partial = target + ".partial", unpacked = request.folder + "/cleanup-v3";
    Fd                    file;  // The part that is here, its size, and its checksum.
    uint64_t              size = 0;
    std::optional<Sha256> sum{ std::in_place };
    std::optional<Error>  error;  // Not of the network.
    Phase                 phase   = Phase::failed;  // The last report.
    uint64_t              percent = 0;
    Clock::time_point     reported;

    DownloadJob(DownloadRequest r, Fn<void(Phase, uint64_t)> p, Fn<void(Result<>)> d) : request(std::move(r)), progress(std::move(p)), done(std::move(d)) {}

    void report(Phase now, uint64_t bytes) {
        const uint64_t part = bytes * 100 / std::max<uint64_t>(request.bytes, 1);
        if (now == phase && (part == percent || ms_since(reported) < 50)) return;
        phase = now, percent = part, reported = Clock::now();
        on_main([job = shared_from_this(), now, bytes] {
            if (job->progress) job->progress(now, bytes);
        });
    }

    // What Hex and Cex write next to a file with the right checksum. A changed file has another time.
    [[nodiscard]] std::string receipt() const {
        struct stat st{};
        ::stat(target.c_str(), &st);
        return std::format(R"({{"bytes":{},"sha256":"{}","modified_ns":{}}})", st.st_size, request.sha256, st.st_mtimespec.tv_sec * 1'000'000'000 + st.st_mtimespec.tv_nsec);
    }
    [[nodiscard]] bool installed() const {
        if (request.archive) return file_exists(unpacked + "/runtime.json") && read_file(unpacked + "/.pin", 64) == request.sha256;
        const auto info = file_info(target);
        return info && std::cmp_equal(info->size, request.bytes) && read_file(receipt_path(target), 4096) == receipt();
    }

    // Continues the part of an earlier job. A file without a receipt is such a part too.
    Result<> open() {
        if (const auto info = file_info(target); info && std::cmp_equal(info->size, request.bytes)) ::rename(target.c_str(), partial.c_str());
        if (const auto info = file_info(partial); info && (info->folder || info->link || std::cmp_greater(info->size, request.bytes))) (void) remove_tree(partial);
        file = Fd(::open(partial.c_str(), O_CREAT | O_RDWR | O_NOFOLLOW | O_CLOEXEC, 0644));
        if (!file) return fail("Could not open partial download file");
        std::vector<char> block(1 << 20);
        for (ssize_t n; !stop.stop_requested() && (n = ::pread(file.fd, block.data(), block.size(), static_cast<off_t>(size))) > 0;) {
            sum->add({ block.data(), static_cast<size_t>(n) });
            report(Phase::running, size += static_cast<uint64_t>(n));
        }
        return {};
    }
    void clear() {
        ::ftruncate(file.fd, 0);
        size = 0;
        sum.emplace();
    }
    Result<> add(std::string_view data) {
        if (data.size() > request.bytes - size) return fail("Download exceeded expected file size");
        if (!write_all(file.fd, data.data(), data.size(), static_cast<off_t>(size))) return fail("Disk write failed while downloading");
        sum->add(data);
        report(Phase::running, size += data.size());
        return {};
    }
    // The answer of the server: `range` and `length` are about the bytes that come now.
    Result<> accept(int64_t status, std::string_view range, int64_t length) {
        const bool continues = status == 206 && size > 0 && range.starts_with(std::format("bytes {}-", size));
        if (!continues && size > 0 && (status == 206 || status == 416)) return clear(), kStopped;  // Another file. The next request starts at 0.
        if (!continues && status != 200) return fail("Download failed (HTTP {})", status);
        const uint64_t whole = static_cast<uint64_t>(length) + (continues ? size : 0);
        if (length >= 0 && whole != request.bytes) return fail("Size mismatch (got {}, expected {})", whole, request.bytes);
        if (!continues) clear();
        return {};
    }

    static Task<Result<>> receive(std::shared_ptr<DownloadJob> job);
    static Task<Result<>> run(std::shared_ptr<DownloadJob> job);
};

}  // namespace cex

// Gives the answers of the server to the job. The session calls one function after the other.
@interface CexReceiver : NSObject <NSURLSessionDataDelegate> {
  @public
    std::shared_ptr<cex::DownloadJob> job;
    cex::Later<cex::Result<>>         ended;
}
@end
@implementation CexReceiver
- (bool)check:(const cex::Result<> &)result of:(NSURLSessionTask *)task {
    if (result) return true;
    if (!job->error) job->error = result.error();
    [task cancel];
    return false;
}
- (void)URLSession:(NSURLSession *)session
                          task:(NSURLSessionTask *)task
    willPerformHTTPRedirection:(NSHTTPURLResponse *)response
                    newRequest:(NSURLRequest *)next
             completionHandler:(void (^)(NSURLRequest *))answer {
    const bool ok = cex::allowed(next.URL, job->request.loopback);
    answer([self check:ok ? cex::Result<>() : cex::fail("Refused redirect to non-HTTPS URL") of:task] ? next : nil);
}
- (void)URLSession:(NSURLSession *)session
              dataTask:(NSURLSessionDataTask *)task
    didReceiveResponse:(NSURLResponse *)response
     completionHandler:(void (^)(NSURLSessionResponseDisposition))answer {
    const auto http = static_cast<NSHTTPURLResponse *>(response);
    const auto ok   = job->error ? cex::Result<>(std::unexpected(*job->error)) : job->accept(http.statusCode, cex::str([http valueForHTTPHeaderField:@"Content-Range"]), http.expectedContentLength);
    answer([self check:ok of:task] ? NSURLSessionResponseAllow : NSURLSessionResponseCancel);
}
- (void)URLSession:(NSURLSession *)session dataTask:(NSURLSessionDataTask *)task didReceiveData:(NSData *)data {
    [data enumerateByteRangesUsingBlock:^(const void * bytes, NSRange range, BOOL * stop) {
        *stop = job->error || ![self check:job->add({ static_cast<const char *>(bytes), range.length }) of:task];
    }];
}
- (void)URLSession:(NSURLSession *)session task:(NSURLSessionTask *)task didCompleteWithError:(NSError *)error {
    ended.send(error ? cex::fail("{}", cex::str(error)) : cex::Result<>());
}
@end

namespace cex {

// One request for the rest of the file. The result is about the network.
Task<Result<>> DownloadJob::receive(std::shared_ptr<DownloadJob> job) {
    CexReceiver * receiver = [CexReceiver new];
    receiver->job          = job;
    job->error.reset();
    NSURLSession * session = [NSURLSession sessionWithConfiguration:NSURLSessionConfiguration.ephemeralSessionConfiguration delegate:receiver delegateQueue:nil];
    NSString *     version = [NSBundle.mainBundle objectForInfoDictionaryKey:@"CFBundleShortVersionString"];
    auto           request = [NSMutableURLRequest requestWithURL:[NSURL URLWithString:ns(job->request.url)]];
    [request setValue:[@"cex/" stringByAppendingString:version ?: @"0"] forHTTPHeaderField:@"User-Agent"];
    if (job->size) [request setValue:ns(std::format("bytes={}-", job->size)) forHTTPHeaderField:@"Range"];
    NSURLSessionDataTask *   task = [session dataTaskWithRequest:request];
    const std::stop_callback cancel(job->stop.get_token(), [task] { [task cancel]; });
    [task resume];
    [session finishTasksAndInvalidate];
    co_await main_thread();  // It sets `ended`.
    auto result = co_await receiver->ended;
    co_await background(Qos::utility);
    co_return result;
}

Task<Result<>> DownloadJob::run(std::shared_ptr<DownloadJob> job) {
    const DownloadRequest & r = job->request;
    if (!allowed([NSURL URLWithString:ns(r.url)], r.loopback)) co_return fail("Invalid download URL");
    if (!make_folders(r.folder)) co_return fail("Could not create models folder");
    // Two programs must not write the same file. The lock ends with the program.
    const Fd lock(::open((r.folder + "/.download.lock").c_str(), O_CREAT | O_RDWR | O_CLOEXEC, 0644));
    if (!lock) co_return fail("Could not open download lock");
    while (::flock(lock.fd, LOCK_EX | LOCK_NB) != 0) {
        if (errno != EWOULDBLOCK) co_return fail("Could not lock models folder");
        job->report(Phase::waiting, 0);
        co_await sleep(500ms);
        co_await background(Qos::utility);
        if (job->stop.stop_requested()) co_return kStopped;
    }
    if (job->installed()) co_return Result<>();
    if (const auto ok = job->open(); !ok) co_return ok;
    // After a lost connection, the next request continues at the same place. After three requests without new bytes, the user must decide.
    for (int requests = 0, empty = 0; job->size < r.bytes; ++requests) {
        const uint64_t before = job->size;
        if (free_space(r.folder) < r.bytes - before) co_return fail("Not enough disk space");
        const auto network = co_await receive(job);
        if (job->stop.stop_requested()) co_return kStopped;
        if (job->error && job->error != kStopped.error()) co_return std::unexpected(*job->error);
        if (network && job->size < r.bytes) co_return fail("Size mismatch (got {}, expected {})", job->size, r.bytes);
        empty = job->size == before ? empty + 1 : 0;
        if (!network && (empty == 3 || requests == 50)) co_return network;
        if (empty) co_await sleep(500ms), co_await background(Qos::utility);
    }
    job->report(Phase::checking, r.bytes);
    if (job->sum->finish() != r.sha256) co_return remove_file(job->partial), fail("Checksum mismatch — please retry");
    job->report(Phase::unpacking, r.bytes);
    ::fsync(job->file.fd);
    if (r.archive) {
        const auto ok = unpack(job->partial, job->unpacked, r.sha256);
        remove_file(job->partial);
        co_return ok;
    }
    if (::rename(job->partial.c_str(), job->target.c_str()) != 0) co_return fail("Could not move model into place");
    (void) write_file(receipt_path(job->target), job->receipt(), 0644);
    co_return Result<>();
}

FileDownload::FileDownload(DownloadRequest request, Fn<void(Phase, uint64_t)> progress, Fn<void(Result<>)> done)
    : job_(std::make_shared<DownloadJob>(std::move(request), std::move(progress), std::move(done))) {
    start([](std::shared_ptr<DownloadJob> job) -> Task<> {
        co_await background(Qos::utility);
        auto result = co_await DownloadJob::run(job);
        co_await main_thread();
        if (const auto done = std::move(job->done)) done(std::move(result));
    }(job_));
}
FileDownload::~FileDownload() {
    job_->progress = {};
    job_->done     = {};
    job_->stop.request_stop();
}

}  // namespace cex
