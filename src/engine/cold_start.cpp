// Startup shortcuts. The linker binds the engine's references to the definition here, so the engine needs no patch.
//
// 1. `MTLCreateSystemDefaultDevice` takes about 18 ms in a new process. `MTLCopyAllDevices` takes about 8 ms
//    and returns the same GPU. Apple silicon has one GPU, so the first entry is the default device.
// 2. The engine needs the device only after it parses the model file. A cold start does both at the same time.
// 3. The engine waits 3 to 5 ms while the kernel maps the weights for the GPU, and again for the other buffers. A cold
//    start does this and the next work of the engine at the same time. This is safe: `requestResidency` is a request,
//    and Metal makes the buffers resident before the first command buffer in all cases.
#include "cold_start.hpp"

#include <CoreFoundation/CoreFoundation.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <pthread.h>

#include <future>
#include <thread>

#if !defined(__aarch64__)
#    error "The device shortcut is valid only on Apple silicon, which has one GPU."
#endif

extern "C" CFArrayRef MTLCopyAllDevices(void);

namespace {

template <class R = id, class... A> R send(id self, const char * selector, A... args) {
    return reinterpret_cast<R (*)(id, SEL, A...)>(objc_msgSend)(self, sel_registerName(selector), args...);
}

std::shared_future<id> early_device;  // Valid only after `begin_cold_start`.
void (*request_residency)(id, SEL) = nullptr;

id find_device() {
    const CFArrayRef devices = MTLCopyAllDevices();
    const void *     device  = devices && CFArrayGetCount(devices) > 0 ? CFArrayGetValueAtIndex(devices, 0) : nullptr;
    if (device) CFRetain(device);
    if (devices) CFRelease(devices);
    return static_cast<id>(const_cast<void *>(device));
}

void request_in_background(id set, SEL selector) {
    CFRetain(set);
    std::thread([set, selector] {
        pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
        request_residency(set, selector);
        CFRelease(set);
    }).detach();
}

void replace_request_residency(id device) {
    const id  descriptor = send(send(reinterpret_cast<id>(objc_getClass("MTLResidencySetDescriptor")), "alloc"), "init");
    const id  set        = send(device, "newResidencySetWithDescriptor:error:", descriptor, static_cast<id *>(nullptr));
    if (Method method = class_getInstanceMethod(object_getClass(set), sel_registerName("requestResidency"))) {
        request_residency = reinterpret_cast<void (*)(id, SEL)>(method_getImplementation(method));
        method_setImplementation(method, reinterpret_cast<IMP>(request_in_background));
    }
    if (set) CFRelease(set);
    if (descriptor) CFRelease(descriptor);
}

}  // namespace

void cex::begin_cold_start() {
    early_device = std::async(std::launch::async, [] {
        pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
        return find_device();
    }).share();
}

extern "C" __attribute__((visibility("hidden"))) id MTLCreateSystemDefaultDevice(void) {
    if (!early_device.valid()) return find_device();
    const id device = early_device.get();
    if (device) CFRetain(device), replace_request_residency(device);
    return device;
}
