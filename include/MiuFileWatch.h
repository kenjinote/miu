#pragma once

#include <cstdint>
#include <mutex>
#include <string>
#include <utility>

// Coordinates background file-time checks without retaining an Editor pointer.
class MiuFileWatch {
public:
    struct Ticket {
        std::uint64_t generation = 0;
        std::uint64_t request = 0;
        std::uint64_t baseline = 0;
        std::wstring path;
    };
    struct Result {
        Ticket ticket;
        std::uint64_t observed = 0;
        bool success = false;
    };

    bool begin(const std::wstring& path, std::uint64_t baseline, Ticket& ticket) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!alive_ || inFlight_ || ready_) return false;
        ticket = Ticket{ generation_, ++nextRequest_, baseline, path };
        currentRequest_ = ticket.request;
        inFlight_ = true;
        return true;
    }

    void cancel(const Ticket& ticket) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (alive_ && inFlight_ && ticket.generation == generation_ && ticket.request == currentRequest_) inFlight_ = false;
    }

    template<typename Notify>
    bool complete(Ticket ticket, bool success, std::uint64_t observed, Notify notify) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!alive_ || !inFlight_ || ticket.generation != generation_ || ticket.request != currentRequest_) return false;
        result_ = Result{ std::move(ticket), observed, success };
        inFlight_ = false;
        ready_ = true;
        // Kept under the lock so shutdown cannot race with posting the notification.
        notify();
        return true;
    }

    bool take(Result& result) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!alive_ || !ready_) return false;
        result = std::move(result_);
        ready_ = false;
        return true;
    }

    void invalidate() {
        std::lock_guard<std::mutex> lock(mutex_);
        ++generation_;
        inFlight_ = false;
        ready_ = false;
    }

    void shutdown() {
        std::lock_guard<std::mutex> lock(mutex_);
        alive_ = false;
        inFlight_ = false;
        ready_ = false;
    }

private:
    std::mutex mutex_;
    std::uint64_t generation_ = 0;
    std::uint64_t nextRequest_ = 0;
    std::uint64_t currentRequest_ = 0;
    bool alive_ = true;
    bool inFlight_ = false;
    bool ready_ = false;
    Result result_;
};
