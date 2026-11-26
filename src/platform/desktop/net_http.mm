// NSURLSession-backed HTTP GET for the simulator (no libcurl / Homebrew needed).
#import <Foundation/Foundation.h>

#include "platform/desktop/desktop_platform.h"

namespace desktop {

platform::HttpResult NetHttp::get(const std::string& url) {
  platform::HttpResult result;
  @autoreleasepool {
    NSURL* u = [NSURL URLWithString:[NSString stringWithUTF8String:url.c_str()]];
    NSMutableURLRequest* req = [NSMutableURLRequest requestWithURL:u
                                                       cachePolicy:NSURLRequestReloadIgnoringLocalCacheData
                                                   timeoutInterval:15];
    [req setValue:@"subway-clock-sim/0.1" forHTTPHeaderField:@"User-Agent"];
    dispatch_semaphore_t done = dispatch_semaphore_create(0);
    __block platform::HttpResult* out = &result;
    NSURLSessionDataTask* task = [[NSURLSession sharedSession]
        dataTaskWithRequest:req
          completionHandler:^(NSData* data, NSURLResponse* resp, NSError* err) {
            if (err) {
              out->error = [[err localizedDescription] UTF8String];
            } else {
              out->status = int([(NSHTTPURLResponse*)resp statusCode]);
              const uint8_t* b = static_cast<const uint8_t*>([data bytes]);
              out->body.assign(b, b + [data length]);
              if (out->status != 200) out->error = "HTTP " + std::to_string(out->status);
            }
            dispatch_semaphore_signal(done);
          }];
    [task resume];
    dispatch_semaphore_wait(done, DISPATCH_TIME_FOREVER);
  }
  return result;
}

}  // namespace desktop
