module;

#include <cstddef>
#include <deque>
#include <functional>
#include <memory>
#include <sys/types.h>
#include <unordered_map>

export module event_loop:scheduler;

import :context;
import :coroutine;

export class Scheduler {
public:
    Scheduler();
    ~Scheduler();

    Scheduler(const Scheduler&) = delete;
    Scheduler& operator=(const Scheduler&) = delete;
    Scheduler(Scheduler&&) = delete;
    Scheduler& operator=(Scheduler&&) = delete;

    // Create a coroutine on the heap with a 64 KB lazy mmap stack and enqueue it
    bool spawn(std::function<void(Scheduler&)> fn);

    // Voluntarily pause the current coroutine and return to the scheduler
    void yield();

    // Non-blocking read/write; parks the coroutine on EAGAIN until epoll signals readiness
    ssize_t async_read(int fd, void* buf, std::size_t count);
    ssize_t async_write(int fd, const void* buf, std::size_t count);

    // Drive all ready and I/O-waiting coroutines until every coroutine finishes
    void run();

private:
    friend void coroutine_trampoline();

    // Single waiter slot per direction (like Go's netpoll rg/wg): stream fds are a
    // single ordered byte stream, so at most one reader and one writer wait at a time.
    struct FdWaiters {
        std::unique_ptr<Coroutine> reader;
        std::unique_ptr<Coroutine> writer;

        bool empty() const {
            return !reader && !writer;
        }
    };

    void update_epoll_interest(int fd, const FdWaiters& waiters);

    Context scheduler_ctx{};
    int epoll_fd = -1;

    // Single ownership via std::unique_ptr moves between:
    // ready_queue -> current -> (waiting[fd].{reader,writer} | ready_queue | reset/destroyed)
    std::deque<std::unique_ptr<Coroutine>> ready_queue;
    std::unordered_map<int, FdWaiters> waiting;
    std::unique_ptr<Coroutine> current;
};
