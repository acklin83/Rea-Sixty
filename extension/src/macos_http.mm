// macOS HTTPS client — NSURLSession behind reasixty::http.
//
// NSURLSession is already async: dataTaskWithRequest completes on a background
// queue. We stash each completed Response in a mutex-guarded map keyed by the
// id begin() handed out, and poll() drains it from the main thread. No extra
// threads of our own, no bundled binary. TLS, DNS and redirects are the OS's
// job. Compiled with -fno-objc-arc (matching the other .mm files), so the
// blocks retain/release the session task explicitly via the shared state.

#import <Foundation/Foundation.h>

#include "HttpClient.h"

#include <atomic>
#include <chrono>
#include <map>
#include <mutex>

// Server-trust delegate for the untrusted-certificate session. A delegate-less
// NSURLSession never asks anybody about the certificate, it just fails the task,
// so the only way to accept the Hue bridge's Signify-signed certificate is a
// second session that HAS a delegate. Name carries the ReaSixty prefix because
// Objective-C classes live in one flat namespace shared with every other REAPER
// extension in the process.
@interface ReaSixtyTrustAnyServerDelegate : NSObject <NSURLSessionDelegate>
@end

@implementation ReaSixtyTrustAnyServerDelegate
- (void)URLSession:(NSURLSession*)session
    didReceiveChallenge:(NSURLAuthenticationChallenge*)challenge
      completionHandler:(void (^)(NSURLSessionAuthChallengeDisposition,
                                  NSURLCredential*))completionHandler
{
    // Only the server-trust challenge is answered blind. A proxy or HTTP-auth
    // challenge still goes to the default handling — this session exists to
    // skip a certificate chain, not to hand credentials to anyone who asks.
    if ([challenge.protectionSpace.authenticationMethod
            isEqualToString:NSURLAuthenticationMethodServerTrust]
        && challenge.protectionSpace.serverTrust)
    {
        completionHandler(NSURLSessionAuthChallengeUseCredential,
                          [NSURLCredential credentialForTrust:
                              challenge.protectionSpace.serverTrust]);
        return;
    }
    completionHandler(NSURLSessionAuthChallengePerformDefaultHandling, nil);
}
@end

namespace reasixty::http {
void extRedirect(uint64_t id, NSURLRequest* next, void (^completionHandler)(NSURLRequest*));
void extMetrics(uint64_t id, NSURLSessionTaskMetrics* metrics);
} // namespace reasixty::http

// ⇨ beginWith()'s sessions (ORC's extensions only, HttpClient.h): redirects are the
// caller's choice and the task metrics tell which address the system connected
// to. The request id rides in taskDescription. trustAny is the Hue case.
@interface ReaSixtyExtTaskDelegate : NSObject <NSURLSessionTaskDelegate>
@property (nonatomic) BOOL trustAny;
@end

@implementation ReaSixtyExtTaskDelegate
- (void)URLSession:(NSURLSession*)session
    didReceiveChallenge:(NSURLAuthenticationChallenge*)challenge
      completionHandler:(void (^)(NSURLSessionAuthChallengeDisposition,
                                  NSURLCredential*))completionHandler
{
    if (self.trustAny
        && [challenge.protectionSpace.authenticationMethod
               isEqualToString:NSURLAuthenticationMethodServerTrust]
        && challenge.protectionSpace.serverTrust)
    {
        completionHandler(NSURLSessionAuthChallengeUseCredential,
                          [NSURLCredential credentialForTrust:
                              challenge.protectionSpace.serverTrust]);
        return;
    }
    completionHandler(NSURLSessionAuthChallengePerformDefaultHandling, nil);
}
- (void)URLSession:(NSURLSession*)session task:(NSURLSessionTask*)task
    willPerformHTTPRedirection:(NSHTTPURLResponse*)response
                    newRequest:(NSURLRequest*)request
             completionHandler:(void (^)(NSURLRequest*))completionHandler
{
    reasixty::http::extRedirect((uint64_t)[task.taskDescription longLongValue], request, completionHandler);
}
- (void)URLSession:(NSURLSession*)session task:(NSURLSessionTask*)task
    didFinishCollectingMetrics:(NSURLSessionTaskMetrics*)metrics
{
    reasixty::http::extMetrics((uint64_t)[task.taskDescription longLongValue], metrics);
}
@end

namespace reasixty::http {
namespace {

std::atomic<uint64_t> g_nextId{1};

struct Pending {
    bool                  done = false;
    Response              response;
    NSURLSessionDataTask* task = nil;   // retained in begin(); for cancel()
    // beginWith() only. done needs the completion and, when wantRemote, the task
    // metrics too: the two arrive on the session's queue in no promised order.
    bool                  follow = true;
    bool                  wantRemote = false;
    bool                  completed = false;
    bool                  haveMetrics = false;
    std::string           remoteIp;
    std::chrono::steady_clock::time_point completedAt{};
};

std::mutex                     g_mutex;
std::map<uint64_t, Pending>    g_requests;

NSURLSession* sharedSession() {
    // One ephemeral session for the whole extension — no cookies, no cache,
    // nothing persisted to disk. Created once.
    static NSURLSession* s_session = nil;
    static std::once_flag s_once;
    std::call_once(s_once, [] {
        NSURLSessionConfiguration* cfg =
            [NSURLSessionConfiguration ephemeralSessionConfiguration];
        cfg.HTTPShouldSetCookies = NO;
        cfg.URLCache = nil;
        s_session = [[NSURLSession sessionWithConfiguration:cfg] retain];
    });
    return s_session;
}

// The same thing with the trust delegate attached. Separate session on purpose:
// the delegate is per-session, so sharing one would make every request in the
// extension certificate-blind instead of just the bridge's. Both the session and
// its delegate are process-lifetime singletons and are never released.
NSURLSession* untrustedCertSession() {
    static NSURLSession* s_session = nil;
    static std::once_flag s_once;
    std::call_once(s_once, [] {
        NSURLSessionConfiguration* cfg =
            [NSURLSessionConfiguration ephemeralSessionConfiguration];
        cfg.HTTPShouldSetCookies = NO;
        cfg.URLCache = nil;
        ReaSixtyTrustAnyServerDelegate* delegate =
            [[ReaSixtyTrustAnyServerDelegate alloc] init];
        s_session = [[NSURLSession sessionWithConfiguration:cfg
                                                   delegate:delegate
                                              delegateQueue:nil] retain];
    });
    return s_session;
}

// The two beginWith() sessions, process-lifetime like the ones above. Separate
// from them so nothing Rea-Sixty sends ever passes this delegate.
NSURLSession* extSession(bool trustAny) {
    static NSURLSession* s_plain = nil;
    static NSURLSession* s_blind = nil;
    static std::once_flag s_once;
    std::call_once(s_once, [] {
        for (int k = 0; k < 2; ++k) {
            NSURLSessionConfiguration* cfg =
                [NSURLSessionConfiguration ephemeralSessionConfiguration];
            cfg.HTTPShouldSetCookies = NO;
            cfg.URLCache = nil;
            ReaSixtyExtTaskDelegate* delegate = [[ReaSixtyExtTaskDelegate alloc] init];
            delegate.trustAny = k == 1;
            NSURLSession* session = [[NSURLSession sessionWithConfiguration:cfg
                                                                   delegate:delegate
                                                              delegateQueue:nil] retain];
            (k == 1 ? s_blind : s_plain) = session;
        }
    });
    return trustAny ? s_blind : s_plain;
}

// How long poll() waits for the metrics after the completion before giving up on
// them (remoteIp stays empty, the caller refuses the answer).
constexpr auto kMetricsGrace = std::chrono::seconds(2);

void finishIfReady(Pending& p)
{
    if (p.done || !p.completed) return;
    if (p.wantRemote && !p.haveMetrics) return;
    p.response.remoteIp = p.remoteIp;
    p.done = true;
}

} // namespace

void extRedirect(uint64_t id, NSURLRequest* next, void (^completionHandler)(NSURLRequest*))
{
    bool follow = true;
    {
        std::lock_guard<std::mutex> lk(g_mutex);
        auto it = g_requests.find(id);
        if (it != g_requests.end()) follow = it->second.follow;
    }
    // nil: the 3xx and its body are the answer (NSURLSession.h).
    completionHandler(follow ? next : nil);
}

void extMetrics(uint64_t id, NSURLSessionTaskMetrics* metrics)
{
    std::string ip;
    // The last transaction is the one that produced the answer.
    NSURLSessionTaskTransactionMetrics* last = metrics.transactionMetrics.lastObject;
    if (last && last.remoteAddress) ip = [last.remoteAddress UTF8String] ?: "";
    std::lock_guard<std::mutex> lk(g_mutex);
    auto it = g_requests.find(id);
    if (it == g_requests.end()) return;
    it->second.haveMetrics = true;
    it->second.remoteIp = ip;
    finishIfReady(it->second);
}

uint64_t beginWith(const std::string& method,
                   const std::string& url,
                   const std::vector<std::string>& headers,
                   const std::string& body,
                   const Options& options)
{
    @autoreleasepool {
        NSString* nsUrl = [NSString stringWithUTF8String:url.c_str()];
        NSURL* u = nsUrl ? [NSURL URLWithString:nsUrl] : nil;
        if (!u) return 0;

        NSMutableURLRequest* req = [NSMutableURLRequest requestWithURL:u];
        req.HTTPMethod = [NSString stringWithUTF8String:method.c_str()];
        req.timeoutInterval = options.timeoutSeconds > 0 ? (NSTimeInterval)options.timeoutSeconds : 20.0;
        for (const std::string& h : headers) {
            const auto colon = h.find(':');
            if (colon == std::string::npos) continue;
            std::string key = h.substr(0, colon);
            std::string val = h.substr(colon + 1);
            if (!val.empty() && val.front() == ' ') val.erase(val.begin());
            NSString* k = [NSString stringWithUTF8String:key.c_str()];
            NSString* v = [NSString stringWithUTF8String:val.c_str()];
            if (k && v) [req setValue:v forHTTPHeaderField:k];
        }
        if (!body.empty()) req.HTTPBody = [NSData dataWithBytes:body.data() length:body.size()];

        const uint64_t id = g_nextId.fetch_add(1);
        {
            std::lock_guard<std::mutex> lk(g_mutex);
            Pending p;
            p.follow = options.followRedirects;
            p.wantRemote = options.wantRemote;
            g_requests[id] = std::move(p);
        }

        NSURLSession* session = extSession(options.allowUntrustedCert);
        NSURLSessionDataTask* task = [session
            dataTaskWithRequest:req
              completionHandler:^(NSData* data, NSURLResponse* resp, NSError* err) {
            Response r;
            if (err) {
                r.error = [[err localizedDescription] UTF8String] ?: "request failed";
            } else {
                if ([resp isKindOfClass:[NSHTTPURLResponse class]]) {
                    NSHTTPURLResponse* http = (NSHTTPURLResponse*)resp;
                    r.status = (long)[http statusCode];
                    NSDictionary* fields = http.allHeaderFields;
                    // ⛔ `id` here is the request number (a uint64_t above), not the ObjC type.
                    for (NSObject* key in fields) {
                        NSObject* value = fields[key];
                        if (![key isKindOfClass:[NSString class]] || ![value isKindOfClass:[NSString class]]) continue;
                        std::string k = [[(NSString*)key lowercaseString] UTF8String] ?: "";
                        std::string v = [(NSString*)value UTF8String] ?: "";
                        r.headers.emplace_back(std::move(k), std::move(v));
                    }
                }
                if (data && data.length) r.body.assign((const char*)data.bytes, data.length);
            }
            std::lock_guard<std::mutex> lk(g_mutex);
            auto it = g_requests.find(id);
            if (it != g_requests.end()) {
                it->second.response = std::move(r);
                it->second.completed = true;
                it->second.completedAt = std::chrono::steady_clock::now();
                finishIfReady(it->second);
            }
        }];
        task.taskDescription = [NSString stringWithFormat:@"%llu", (unsigned long long)id];

        {
            std::lock_guard<std::mutex> lk(g_mutex);
            auto it = g_requests.find(id);
            if (it != g_requests.end()) it->second.task = [task retain];
        }
        [task resume];
        return id;
    }
}

uint64_t begin(const std::string& method,
               const std::string& url,
               const std::vector<std::string>& headers,
               const std::string& body,
               int timeoutSeconds,
               bool allowUntrustedCert)
{
    @autoreleasepool {
        NSString* nsUrl = [NSString stringWithUTF8String:url.c_str()];
        NSURL* u = nsUrl ? [NSURL URLWithString:nsUrl] : nil;
        if (!u) return 0;

        NSMutableURLRequest* req = [NSMutableURLRequest requestWithURL:u];
        req.HTTPMethod = [NSString stringWithUTF8String:method.c_str()];
        req.timeoutInterval = timeoutSeconds > 0 ? (NSTimeInterval)timeoutSeconds : 20.0;
        for (const std::string& h : headers) {
            const auto colon = h.find(':');
            if (colon == std::string::npos) continue;
            std::string key = h.substr(0, colon);
            std::string val = h.substr(colon + 1);
            // Trim one leading space after the colon, the usual header form.
            if (!val.empty() && val.front() == ' ') val.erase(val.begin());
            [req setValue:[NSString stringWithUTF8String:val.c_str()]
                forHTTPHeaderField:[NSString stringWithUTF8String:key.c_str()]];
        }
        if (!body.empty()) {
            req.HTTPBody = [NSData dataWithBytes:body.data() length:body.size()];
        }

        const uint64_t id = g_nextId.fetch_add(1);
        {
            std::lock_guard<std::mutex> lk(g_mutex);
            g_requests[id] = Pending{};
        }

        NSURLSession* session =
            allowUntrustedCert ? untrustedCertSession() : sharedSession();
        NSURLSessionDataTask* task = [session
            dataTaskWithRequest:req
              completionHandler:^(NSData* data, NSURLResponse* resp, NSError* err) {
            Response r;
            if (err) {
                r.error = [[err localizedDescription] UTF8String] ?: "request failed";
            } else {
                if ([resp isKindOfClass:[NSHTTPURLResponse class]]) {
                    r.status = (long)[(NSHTTPURLResponse*)resp statusCode];
                }
                if (data && data.length) {
                    r.body.assign((const char*)data.bytes, data.length);
                }
            }
            std::lock_guard<std::mutex> lk(g_mutex);
            auto it = g_requests.find(id);
            if (it != g_requests.end()) {         // still wanted (not cancelled)
                it->second.done = true;
                it->second.response = std::move(r);
            }
        }];

        {
            std::lock_guard<std::mutex> lk(g_mutex);
            auto it = g_requests.find(id);
            if (it != g_requests.end()) it->second.task = [task retain];
        }
        [task resume];
        return id;
    }
}

bool poll(uint64_t id, Response& out)
{
    std::lock_guard<std::mutex> lk(g_mutex);
    auto it = g_requests.find(id);
    if (it == g_requests.end()) {
        // Unknown id — treat as a finished transport error so nobody waits
        // forever on a request that was cancelled or never existed.
        out = Response{};
        out.error = "unknown request";
        return true;
    }
    if (!it->second.done && it->second.completed
        && std::chrono::steady_clock::now() - it->second.completedAt > kMetricsGrace) {
        it->second.done = true;   // no metrics came: remoteIp stays empty
    }
    if (!it->second.done) return false;
    out = std::move(it->second.response);
    if (it->second.task) [it->second.task release];
    g_requests.erase(it);
    return true;
}

void cancel(uint64_t id)
{
    NSURLSessionDataTask* task = nil;
    {
        std::lock_guard<std::mutex> lk(g_mutex);
        auto it = g_requests.find(id);
        if (it == g_requests.end()) return;
        task = it->second.task;
        g_requests.erase(it);   // completion handler will find no entry and drop its result
    }
    [task cancel];
    [task release];
}

} // namespace reasixty::http
