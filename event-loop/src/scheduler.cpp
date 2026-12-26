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
thread_local Scheduler* active_scheduler = nullptr;
}

void coroutine_trampoline() {
    Scheduler* sched = active_scheduler;
    Coroutine* coro = sched->current.get();

    try {
        coro->entry(*sched);
    } catch (const std::exception& ex) {
        std::fprintf(stderr, "Uncaught exception in coroutine: %s\n", ex.what());
    } catch (...) {
        std::fprintf(stderr, "Uncaught unknown exception in coroutine\n");
    }

    coro->state = CoroutineState::Finished;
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
    ev.events = EPOLLONESHOT | EPOLLERR | EPOLLHUP;
    if (waiters.reader) {
        ev.events |= EPOLLIN;
    }
    if (waiters.writer) {
        ev.events |= EPOLLOUT;
    }
    ev.data.fd = fd;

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
                // Already moved into waiting[fd] during async_read/async_write
            } else if (current->state == CoroutineState::Finished) {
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
                    update_epoll_interest(fd, waiters);
                }
            }
        }
    }

    active_scheduler = prev_scheduler;
}
