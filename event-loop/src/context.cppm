module;

#include <cstddef>
#include <cstdint>

export module event_loop:context;

// Field offsets must match the hardcoded [rdi + N] / [rsi + N] offsets in context_switch.S.
export struct Context {
    std::uint64_t rsp = 0; // offset 0
    std::uint64_t rip = 0; // offset 8
    std::uint64_t rbp = 0; // offset 16
    std::uint64_t rbx = 0; // offset 24
    std::uint64_t r12 = 0; // offset 32
    std::uint64_t r13 = 0; // offset 40
    std::uint64_t r14 = 0; // offset 48
    std::uint64_t r15 = 0; // offset 56
};

static_assert(offsetof(Context, rsp) == 0);
static_assert(offsetof(Context, rip) == 8);
static_assert(offsetof(Context, rbp) == 16);
static_assert(offsetof(Context, rbx) == 24);
static_assert(offsetof(Context, r12) == 32);
static_assert(offsetof(Context, r13) == 40);
static_assert(offsetof(Context, r14) == 48);
static_assert(offsetof(Context, r15) == 56);
static_assert(sizeof(Context) == 64);

// extern "C" disables C++ name mangling so the linker matches `.global context_switch`
// in src/context_switch.S. System V AMD64 ABI passes `from` in rdi, `to` in rsi.
export extern "C" void context_switch(Context* from, Context* to) noexcept;
