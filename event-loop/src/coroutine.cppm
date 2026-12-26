module;

#include <cstddef>
#include <cstdint>
#include <functional>
#include <sys/mman.h>
#include <utility>

export module event_loop:coroutine;

import :context;

export class Scheduler;

export enum class CoroutineState {
    Ready,
    Running,
    WaitingIO,
    Finished,
};

export struct Coroutine {
    static constexpr std::size_t kGuardSize = 4096;
    static constexpr std::size_t kStackSize = 64 * 1024;

    Context ctx{};
    void* map_base = nullptr;
    std::size_t map_size = 0;

    CoroutineState state = CoroutineState::Ready;
    std::function<void(Scheduler&)> entry;

    explicit Coroutine(std::function<void(Scheduler&)> fn)
        : entry(std::move(fn)) {}

    ~Coroutine() {
        if (map_base != nullptr) {
            ::munmap(map_base, map_size);
        }
    }

    Coroutine(const Coroutine&) = delete;
    Coroutine& operator=(const Coroutine&) = delete;
    Coroutine(Coroutine&&) = delete;
    Coroutine& operator=(Coroutine&&) = delete;

    bool init_stack(void (*trampoline)()) {
        map_size = kGuardSize + kStackSize;
        void* ptr = ::mmap(nullptr,
                           map_size,
                           PROT_READ | PROT_WRITE,
                           MAP_PRIVATE | MAP_ANONYMOUS,
                           -1,
                           0);
        if (ptr == MAP_FAILED) {
            map_size = 0;
            return false;
        }

        if (::mprotect(ptr, kGuardSize, PROT_NONE) != 0) {
            ::munmap(ptr, map_size);
            map_size = 0;
            return false;
        }

        map_base = ptr;
        auto stack_end = reinterpret_cast<std::uintptr_t>(map_base) + map_size;

        // System V x86-64 ABI: on function entry, rsp % 16 == 8
        ctx.rsp = (stack_end & ~std::uintptr_t{0xF}) - 8;
        ctx.rip = reinterpret_cast<std::uint64_t>(trampoline);
        return true;
    }
};
