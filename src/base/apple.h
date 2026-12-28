// Bridges between C++ and Foundation. Objective-C++ files only.
#pragma once
#import <Foundation/Foundation.h>

#include "cf.hpp"
#include "core.hpp"

namespace cex {

inline NSString * ns(std::string_view s) {
    NSString * out = [[NSString alloc] initWithBytes:s.data() length:s.size() encoding:NSUTF8StringEncoding];
    return out ? out : [NSString string];  // A constant here would load Foundation at the start of each program.
}
inline NSURL * ns_url(std::string_view path) { return [NSURL fileURLWithPath:ns(path)]; }
inline std::string str(NSString * s) {
    const char * c = s.UTF8String;
    return c ? std::string(c, [s lengthOfBytesUsingEncoding:NSUTF8StringEncoding]) : std::string();
}
inline std::string str(NSError * e) { return e ? str(e.localizedDescription) : std::string("unknown error"); }

}  // namespace cex
