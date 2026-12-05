// A one-slot-at-a-time command queue between the debug channel's HTTP thread
// and the UI thread.
//
// The HTTP thread must not touch client/window state (the compositor owns it),
// so it parks the command here and blocks until the render loop has answered.
// The wait is bounded: a debugger that hangs the caller on a stalled UI is worse
// than one that reports a timeout.

#pragma once

#include <condition_variable>
#include <deque>
#include <mutex>
#include <set>
#include <string>

namespace rtsc::debug {

struct PendingCommand {
    std::string body;
    std::string reply;
    bool done = false;
    // Identifies the queued command Pop() returned so Answer() can complete it.
    // Opaque to callers; the queue owns the lifetime.
    void* handle = nullptr;
};

class PendingCommandQueue {
 public:
    // Called on the HTTP thread: enqueues the command and waits up to `timeout`
    // for the UI thread to answer. Returns the reply, or an ok=false error when
    // the UI thread did not respond in time.
    std::string Run(const std::string& json_body);

    // Same contract with an explicit wait budget. A test needs to reach the
    // timeout branch without sleeping five seconds.
    std::string RunWithTimeout(const std::string& json_body, int timeout_ms);

    // Called on the UI thread: takes the next queued command. Returns false when
    // nothing is pending, so the render loop never blocks.
    bool Pop(PendingCommand& out);

    // Called on the UI thread: completes the command taken by Pop(), waking the
    // waiting HTTP thread. The reply goes to the command Pop() returned, so a
    // render loop that drains the queue before answering still reaches every
    // caller (a single in-flight slot would strand the earlier ones).
    void Answer(const std::string& reply);

    // Same contract, but completes exactly the command Pop() returned in
    // command. Required when a loop drains several commands before answering.
    void AnswerTo(const PendingCommand& command, const std::string& reply);

    // Answers every queued command with the same reply and returns how many
    // were answered. For a UI owner that cannot serve them -- a modal dialog
    // owns the message loop while it is up, so the render loop is not running
    // and nothing else will ever pop the queue. Without this the caller of
    // Run() waits out its whole budget and reports "ui thread did not answer",
    // which is indistinguishable from a hung UI. Answering with an explicit
    // refusal turns that into a fact the operator can act on.
    unsigned AnswerAllWith(const std::string& reply);

    // Number of commands ever enqueued. Diagnostic only.
    unsigned enqueued() const;

    // True while Pop() has taken a command that Run() has not yet returned.
    // A timeout must clear it: the command lives on the caller's stack, so a
    // later Answer/AnswerTo would write through a dangling pointer.
    bool has_in_flight() const;

    // Answers aimed at a command whose Run() already returned. The queue must
    // reject them instead of writing into the caller's dead stack frame.
    unsigned orphaned_answer_count() const;

 private:
    mutable std::mutex mutex_;
    std::condition_variable cv_;
    std::deque<PendingCommand*> queue_;
    // Every command Pop() has handed out whose Run() is still waiting. A set
    // is required: the render loop drains several commands before answering,
    // and each caller must still be reachable through Answer/AnswerTo.
    std::set<PendingCommand*> in_flight_;
    // The command the last Pop() returned, for the legacy Answer() entry.
    PendingCommand* last_popped_ = nullptr;
    unsigned enqueued_ = 0;
    unsigned orphaned_answers_ = 0;
};

}  // namespace rtsc::debug
