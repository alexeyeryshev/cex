// Typed Objective-C messages from C++, so the app needs no Objective-C++ source.
#pragma once
#include <objc/message.h>
#include <objc/runtime.h>

namespace cex {

template <class R = id, class... A> R send(id self, const char * selector, A... args) {
    return reinterpret_cast<R (*)(id, SEL, A...)>(objc_msgSend)(self, sel_registerName(selector), args...);
}
template <class R = id, class... A> R send(const char * cls, const char * selector, A... args) {
    return send<R>(reinterpret_cast<id>(objc_getClass(cls)), selector, args...);
}
inline id ns(const char * s) { return send("NSString", "stringWithUTF8String:", s); }

extern "C" void * objc_autoreleasePoolPush(void);
extern "C" void   objc_autoreleasePoolPop(void *);
struct Pool {
    void * p = objc_autoreleasePoolPush();
    ~Pool() { objc_autoreleasePoolPop(p); }
};

}  // namespace cex
