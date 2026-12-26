module;

#include <cassert>
#include <cerrno>
#include <cstddef>
#include <cstdio>
#include <exception>
#include <functional>
#include <memory>
#include <sys/epoll.h>
#include <sys/types.h>
#include <unistd.h>
#include <utility>

module event_loop;

namespace {
// Non-owning pointer to the Scheduler currently driving this thread, so
// coroutine_trampoline() can find `current` and `scheduler_ctx`.
thread_local Scheduler* active_scheduler = nullptr;
}

void coroutine_trampoline() {
    Scheduler* sched = active_scheduler;
    Coroutine* coro = sched->current.get();

    // Catch exceptions here so they never unwind off the custom 64 KB coroutine stack.
    try {
        coro->entry(*sched);
    } catch (const std::exception& ex) {
        std::fprintf(stderr, "Uncaught exception in coroutine: %s\n", ex.what());
    } catch (...) {
        std::fprintf(stderr, "Uncaught unknown exception in coroutine\n");
    }

    coro->state = CoroutineState::Finished;
    // Saving into &coro->ctx is unused (this coroutine never resumes), but context_switch
    // unconditionally writes to `from` (rdi), so pass a valid sink.
    context_switch(&coro->ctx, &sched->scheduler_ctx);
}

Scheduler::Scheduler() {
    epoll_fd = ::epoll_create1(EPOLL_CLOEXEC);
    if (epoll_fd < 0) {
        std::perror("epoll_create1");
    }
}

Scheduler::~Scheduler() {
    if (epoll_fd >= 0) {
        ::close(epoll_fd);
    }
}

bool Scheduler::spawn(std::function<void(Scheduler&)> fn) {
    auto coro = std::make_unique<Coroutine>(std::move(fn));
    if (!coro->init_stack(&coroutine_trampoline)) {
        return false;
    }
    ready_queue.push_back(std::move(coro));
    return true;
}

void Scheduler::yield() {
    current->state = CoroutineState::Ready;
    context_switch(&current->ctx, &scheduler_ctx);
}

void Scheduler::update_epoll_interest(int fd, const FdWaiters& waiters) {
    epoll_event ev{};
    // EPOLLONESHOT disarms the entire fd after a single epoll_wait notification, so
    // run() must call update_epoll_interest() again if the other direction still waits.
    ev.events = EPOLLONESHOT | EPOLLERR | EPOLLHUP;
    // Only subscribe to directions that actually have a waiter; subscribing to EPOLLOUT
    // unconditionally would busy-loop because sockets/pipes are usually writable.
    if (waiters.reader) {
        ev.events |= EPOLLIN;
    }
    if (waiters.writer) {
        ev.events |= EPOLLOUT;
    }
    ev.data.fd = fd;

    // ADD registers a new fd; if epoll already tracks it (EEXIST), MOD updates/re-arms it.
    if (::epoll_ctl(epoll_fd, EPOLL_CTL_ADD, fd, &ev) == -1) {
        if (errno == EEXIST) {
            if (::epoll_ctl(epoll_fd, EPOLL_CTL_MOD, fd, &ev) == -1) {
                std::perror("epoll_ctl MOD");
            }
        } else {
            std::perror("epoll_ctl ADD");
        }
    }
}

ssize_t Scheduler::async_read(int fd, void* buf, std::size_t count) {
    while (true) {
        ssize_t n = ::read(fd, buf, count);
        if (n >= 0) {
            return n;
        }
        if (errno == EINTR) {
            continue;
        }
        if (errno != EAGAIN && errno != EWOULDBLOCK) {
            return -1;
        }

        // EAGAIN / EWOULDBLOCK: kernel receive buffer is empty right now. Park only this
        // coroutine instead of blocking the thread. Save coro_ctx before std::move(current)
        // transfers ownership into waiting[fd].reader and leaves `current == nullptr`.
        current->state = CoroutineState::WaitingIO;
        Context* coro_ctx = &current->ctx;
        FdWaiters& waiters = waiting[fd];
        assert(!waiters.reader && "multiple concurrent readers on same fd");
        waiters.reader = std::move(current);
        update_epoll_interest(fd, waiters);
        context_switch(coro_ctx, &scheduler_ctx);
    }
}

ssize_t Scheduler::async_write(int fd, const void* buf, std::size_t count) {
    while (true) {
        ssize_t n = ::write(fd, buf, count);
        if (n >= 0) {
            return n;
        }
        if (errno == EINTR) {
            continue;
        }
        if (errno != EAGAIN && errno != EWOULDBLOCK) {
            return -1;
        }

        // EAGAIN / EWOULDBLOCK: kernel send buffer is completely full (0 bytes fit).
        // Park until epoll reports EPOLLOUT (space drained); caller loops for partial writes.
        current->state = CoroutineState::WaitingIO;
        Context* coro_ctx = &current->ctx;
        FdWaiters& waiters = waiting[fd];
        assert(!waiters.writer && "multiple concurrent writers on same fd");
        waiters.writer = std::move(current);
        update_epoll_interest(fd, waiters);
        context_switch(coro_ctx, &scheduler_ctx);
    }
}

void Scheduler::run() {
    Scheduler* prev_scheduler = active_scheduler;
    active_scheduler = this;

    constexpr int kMaxEvents = 64;
    epoll_event events[kMaxEvents];

    while (!ready_queue.empty() || !waiting.empty()) {
        if (!ready_queue.empty()) {
            current = std::move(ready_queue.front());
            ready_queue.pop_front();
            current->state = CoroutineState::Running;

            context_switch(&scheduler_ctx, &current->ctx);

            if (current == nullptr) {
                // Moved into waiting[fd].{reader,writer} during async_read/async_write
            } else if (current->state == CoroutineState::Finished) {
                // Destroy and munmap the coroutine stack safely from the scheduler's OS stack
                current.reset();
            } else if (current->state == CoroutineState::Ready) {
                ready_queue.push_back(std::move(current));
            }
        } else {
            int n = ::epoll_wait(epoll_fd, events, kMaxEvents, -1);
            if (n < 0) {
                if (errno == EINTR) {
                    continue;
                }
                std::perror("epoll_wait");
                break;
            }

            for (int i = 0; i < n; ++i) {
                int fd = events[i].data.fd;
                auto ev = events[i].events;

                auto it = waiting.find(fd);
                if (it == waiting.end()) {
                    continue;
                }

                FdWaiters& waiters = it->second;
                bool err_or_hup = (ev & (EPOLLERR | EPOLLHUP)) != 0;

                if ((err_or_hup || (ev & EPOLLIN)) && waiters.reader) {
                    waiters.reader->state = CoroutineState::Ready;
                    ready_queue.push_back(std::move(waiters.reader));
                }

                if ((err_or_hup || (ev & EPOLLOUT)) && waiters.writer) {
                    waiters.writer->state = CoroutineState::Ready;
                    ready_queue.push_back(std::move(waiters.writer));
                }

                if (waiters.empty()) {
                    ::epoll_ctl(epoll_fd, EPOLL_CTL_DEL, fd, nullptr);
                    waiting.erase(it);
                } else {
                    // Re-arm EPOLLONESHOT because firing once disarms the entire fd
                    update_epoll_interest(fd, waiters);
                }
            }
        }
    }

    active_scheduler = prev_scheduler;
}
