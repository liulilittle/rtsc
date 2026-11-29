#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace rtsc::p2p {

enum class SessionState {
    kIdle,
    kGathering,
    kSignaling,
    kPunching,
    kConnected,
    kFailed,
};

enum class SessionEvent {
    kStart,
    kGatheringComplete,
    kSignalingComplete,
    kPunchSucceeded,
    kPunchFailed,
    kTimeout,
    kCancelled,
    kError,
    kReset,
};

const char* SessionStateName(SessionState s);
const char* SessionEventName(SessionEvent e);

class P2PSession {
  public:
    P2PSession() = default;

    bool Transition(SessionEvent event, const char* reason = nullptr);
    bool CanTransition(SessionEvent event) const;

    SessionState state() const { return state_; }
    SessionState previous_state() const { return previous_state_; }
    SessionEvent last_event() const { return last_event_; }
    const std::string& reason() const { return reason_; }
    unsigned transition_count() const { return transition_count_; }
    const std::vector<SessionState>& history() const { return history_; }

    void Reset();

  private:
    void Record(SessionState next, SessionEvent event, const char* reason);

    SessionState state_ = SessionState::kIdle;
    SessionState previous_state_ = SessionState::kIdle;
    SessionEvent last_event_ = SessionEvent::kReset;
    std::string reason_;
    unsigned transition_count_ = 0;
    std::vector<SessionState> history_{SessionState::kIdle};
};

}  // namespace rtsc::p2p
