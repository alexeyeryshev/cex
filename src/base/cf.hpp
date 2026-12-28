// Owns Core Foundation objects: `const Cf<CGEventRef> e(CGEventCreateKeyboardEvent(...));`
#pragma once
#include <CoreFoundation/CoreFoundation.h>
#include <memory>
#include <type_traits>

namespace cex {

struct CfRelease {
    void operator()(const void * p) const { CFRelease(p); }
};
template <class Ref> using Cf = std::unique_ptr<std::remove_pointer_t<Ref>, CfRelease>;

}  // namespace cex
