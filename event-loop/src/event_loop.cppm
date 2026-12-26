// Primary module interface: external files (like main.cpp) cannot import partitions
// directly in C++20, so this file re-exports all three under `import event_loop;`.
export module event_loop;

export import :context;
export import :coroutine;
export import :scheduler;
