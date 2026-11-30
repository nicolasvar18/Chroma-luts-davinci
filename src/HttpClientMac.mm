#import <Foundation/Foundation.h>
#include "HttpClient.h"

namespace Chroma {

HttpResponse HttpPostJson(const std::string& url, const std::vector<std::pair<std::string, std::string>>& headers,
                          const std::string& body, int timeoutSeconds) {
    HttpResponse res;
    @autoreleasepool {
        NSURL* nsurl = [NSURL URLWithString:[NSString stringWithUTF8String:url.c_str()]];
        if (!nsurl) { res.error = "invalid URL"; return res; }
        NSMutableURLRequest* req = [NSMutableURLRequest requestWithURL:nsurl];
        req.HTTPMethod = @"POST";
        req.timeoutInterval = timeoutSeconds;
        [req setValue:@"application/json" forHTTPHeaderField:@"Content-Type"];
        for (const auto& h : headers) {
            [req setValue:[NSString stringWithUTF8String:h.second.c_str()] forHTTPHeaderField:[NSString stringWithUTF8String:h.first.c_str()]];
        }
        req.HTTPBody = [NSData dataWithBytes:body.data() length:body.size()];

        NSURLSessionConfiguration* cfg = [NSURLSessionConfiguration ephemeralSessionConfiguration];
        cfg.timeoutIntervalForRequest = timeoutSeconds;
        cfg.timeoutIntervalForResource = timeoutSeconds;
        NSURLSession* session = [NSURLSession sessionWithConfiguration:cfg];

        dispatch_semaphore_t sem = dispatch_semaphore_create(0);
        __block NSData* outData = nil;
        __block NSInteger outStatus = 0;
        __block NSString* outError = nil;
        NSURLSessionDataTask* task = [session dataTaskWithRequest:req completionHandler:^(NSData* data, NSURLResponse* response, NSError* error) {
            outData = data;
            if ([response isKindOfClass:[NSHTTPURLResponse class]]) outStatus = ((NSHTTPURLResponse*)response).statusCode;
            if (error) outError = [error localizedDescription];
            dispatch_semaphore_signal(sem);
        }];
        [task resume];
        dispatch_semaphore_wait(sem, dispatch_time(DISPATCH_TIME_NOW, (int64_t)(timeoutSeconds + 5) * NSEC_PER_SEC));
        [session finishTasksAndInvalidate];

        if (outError) { res.error = [outError UTF8String]; return res; }
        if (outStatus == 0 && !outData) { res.error = "request timed out"; return res; }
        res.ok = true;
        res.status = (int)outStatus;
        if (outData) res.body.assign((const char*)outData.bytes, outData.length);
    }
    return res;
}

} // namespace Chroma
