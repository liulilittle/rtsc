// One-at-a-time command queue between the debug channel's HTTP thread and the
// UI thread. See the header for the threading contract.

#include "rtsc/debug/pending_command_queue.h"

#include <chrono>

namespace rtsc::debug {

std::string PendingCommandQueue::Run(const std::string& json_body) {
    return RunWithTimeout(json_body, 5000);
}

std::string PendingCommandQueue::RunWithTimeout(const std::string& json_body,
                                                 int timeout_ms) {
    PendingCommand cmd;
    cmd.body = json_body;
    {
        std::lock_guard<std::mutex> lk(mutex_);
        queue_.push_back(&cmd);
        ++enqueued_;
    }
    cv_.notify_all();

    std::unique_lock<std::mutex> lk(mutex_);
    // Bounded: the render loop drains this every iteration, and a debugger must
    // never hang the HTTP thread on a stalled UI. Five seconds covers the
    // window between "the dialog confirmed" and "the first render-loop
    // iteration": a command issued right after a connection starts would
    // otherwise time out before the loop ever runs (the loop is what drains
    // the queue), and the operator would see "ui thread did not answer" for a
    // perfectly healthy session.
    const bool finished = cv_.wait_for(
        lk, std::chrono::milliseconds(timeout_ms),
        [&] { return cmd.done; });
    if (!finished) {
        // The command may still be in the deque (UI thread not running). Remove
        // it so a later Pop() does not answer into a dead stack frame.
        bool removed = false;
        for (auto it = queue_.begin(); it != queue_.end(); ++it) {
            if (*it == &cmd) {
                queue_.erase(it);
                removed = true;
                break;
            }
        }
        // If it was already taken by Pop(), the UI thread holds a pointer to
        // this stack frame, which dies when Run returns. Detach it so a later
        // Answer/AnswerTo cannot write through the dangling pointer.
        // Detach so a later Answer()/AnswerTo() treats the handle as orphaned.
        // last_popped_ deliberately stays: it is the only record of what the
        // UI thread may still answer, and it is never dereferenced before the
        // in-flight lookup fails.
        if (!removed) in_flight_.erase(&cmd);
        return "\"ok\":false,\"error\":\"ui thread did not answer\"";
    }
    return cmd.reply;
}

bool PendingCommandQueue::Pop(PendingCommand& out) {
    std::lock_guard<std::mutex> lk(mutex_);
    if (queue_.empty()) return false;
    PendingCommand* cmd = queue_.front();
    queue_.pop_front();
    // The caller answers through this handle, not through a single in-flight
    // slot: a drain loop may Pop several commands before it Answers the first.
    out.handle = cmd;
    in_flight_.insert(cmd);
    last_popped_ = cmd;
    // Copy the body so the caller works on stable storage; the reply is written
    // back through Answer().
    out.body = cmd->body;
    out.reply.clear();
    out.done = false;
    return true;
}
void PendingCommandQueue::Answer(const std::string& reply) {
    PendingCommand* cmd = nullptr;
    {
        std::lock_guard<std::mutex> lk(mutex_);
        cmd = last_popped_;
        if (cmd == nullptr) return;
        // A command whose Run() already timed out has a dead stack frame
        // behind this handle, so completing it would corrupt memory.
        if (in_flight_.erase(cmd) == 0) {
            last_popped_ = nullptr;
            ++orphaned_answers_;
            return;
        }
        last_popped_ = nullptr;
        cmd->reply = reply;
        cmd->done = true;
    }
    cv_.notify_all();
}

void PendingCommandQueue::AnswerTo(const PendingCommand& command,
                                   const std::string& reply) {
    PendingCommand* cmd = static_cast<PendingCommand*>(command.handle);
    if (cmd == nullptr) return;
    {
        std::lock_guard<std::mutex> lk(mutex_);
        // A command whose Run() already timed out has a dead stack frame
        // behind this handle. Writing reply/done through it would corrupt
        // whatever now occupies that memory, so refuse and count it.
        if (in_flight_.erase(cmd) == 0) {
            ++orphaned_answers_;
            return;
        }
        if (last_popped_ == cmd) last_popped_ = nullptr;
        cmd->reply = reply;
        cmd->done = true;
    }
    cv_.notify_all();
}

unsigned PendingCommandQueue::AnswerAllWith(const std::string& reply) {
    unsigned answered = 0;
    {
        std::lock_guard<std::mutex> lk(mutex_);
        // Every pointer in queue_ belongs to a Run() call that is still waiting
        // on cv_ (a timed-out caller removes its own entry under this same
        // lock), so writing reply/done here cannot touch a dead stack frame.
        // Commands already handed out by Pop() live in in_flight_ instead and
        // are answered by the pop loop, which still has their handles.
        while (!queue_.empty()) {
            PendingCommand* cmd = queue_.front();
            queue_.pop_front();
            cmd->reply = reply;
            cmd->done = true;
            ++answered;
        }
    }
    cv_.notify_all();
    return answered;
}

unsigned PendingCommandQueue::enqueued() const {
    std::lock_guard<std::mutex> lk(mutex_);
    return enqueued_;
}

bool PendingCommandQueue::has_in_flight() const {
    std::lock_guard<std::mutex> lk(mutex_);
    return !in_flight_.empty();
}

unsigned PendingCommandQueue::orphaned_answer_count() const {
    std::lock_guard<std::mutex> lk(mutex_);
    return orphaned_answers_;
}

}  // namespace rtsc::debug
