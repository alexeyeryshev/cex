// Two corrections for the memory that the engine uses. The linker binds only the references in this library to these functions.
#include <chrono>
#include <cstdlib>
#include <malloc/malloc.h>
#include <new>
#include <sys/mman.h>
#include <thread>
#include <unistd.h>

// malloc keeps the memory of a large block after the free, until the process ends. The engine unpacks the weights of its decoder
// into 30 MB of temporary buffers, so each process would need this memory for nothing. Here, a large block gets new empty pages
// before the free. MADV_FREE_REUSABLE is not enough: if other code gets the block, macOS does not count its memory again.
void operator delete(void * p) noexcept {
    constexpr size_t kLarge = 2 << 20, kPage = 1 << 14;  // Such a block has pages of its own.
    if (const size_t n = malloc_size(p); n >= kLarge) ::mmap(p, n / kPage * kPage, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE | MAP_FIXED, -1, 0);
    std::free(p);
}
void operator delete(void * p, size_t) noexcept { ::operator delete(p); }

// After one second without work, macOS takes the model out of the memory of the GPU, and the next run needs 25 ms more. So the
// engine asks for this memory again and again after each run. It does this each 5 ms, which wakes the Mac 200 times in a second,
// but 0.9 s is enough. This loop is the only code in the library that calls `usleep`. `open` in engine.cpp sets its length.
extern "C" __attribute__((visibility("hidden"))) int usleep(useconds_t us) {
    using namespace std::chrono_literals;
    std::this_thread::sleep_for(us == 5'000 ? 900ms : std::chrono::microseconds(us));
    return 0;
}
