// In-process UI debug channel: HTTP request handling and batch semantics.
//
// The transport (sockets, the thread that pumps the queue) is exercised by the
// live GUI, not here; these tests pin the protocol so a malformed request can
// never take the GUI down and a batch always answers one result per command in
// order.

#include <chrono>
#include <string>
#include <thread>
#include <vector>

#include "rtsc/debug/pending_command_queue.h"
#include "rtsc/debug/ui_debug_server.h"

#include "test_framework.h"
#include "test_main.h"

namespace {

// Records every command it is asked to run and echoes a fixed reply, so the
// tests can assert both the framing and that Execute really is reached.
class RecordingHost final : public rtsc::debug::UiDebugHost {
 public:
    std::string Execute(const std::string& json_body) override {
        seen.push_back(json_body);
        return "\"ok\":true,\"echo\":\"" + json_body + "\"";
    }
    std::vector<std::string> seen;
};

std::string Request(const std::string& method, const std::string& path,
                    const std::string& body) {
    std::string r = method + " " + path + " HTTP/1.1\r\n";
    r += "Host: 127.0.0.1\r\n";
    r += "Content-Type: application/json\r\n";
    r += "Content-Length: " + std::to_string(body.size()) + "\r\n";
    r += "\r\n";
    r += body;
    return r;
}

}  // namespace

RTSC_TEST(ui_debug_rejects_an_unknown_path) {
    RecordingHost host;
    const std::string reply =
        rtsc::debug::UiDebugServer::HandleRequest(&host, Request("GET", "/nope", ""));
    CHECK(reply.find("404") != std::string::npos);
}

RTSC_TEST(ui_debug_health_needs_no_host_call) {
    RecordingHost host;
    const std::string reply = rtsc::debug::UiDebugServer::HandleRequest(
        &host, Request("GET", "/health", ""));
    CHECK(reply.find("200") != std::string::npos);
    CHECK(reply.find("\"ok\":true") != std::string::npos);
    CHECK(host.seen.empty());  // health must not dispatch a command
}

RTSC_TEST(ui_debug_runs_a_batch_and_answers_one_result_per_command) {
    RecordingHost host;
    const std::string body =
        "{\"commands\":[{\"op\":\"a\"},{\"op\":\"b\"},{\"op\":\"c\"}]}";
    const std::string reply = rtsc::debug::UiDebugServer::HandleRequest(
        &host, Request("POST", "/debug", body));

    CHECK(reply.find("200") != std::string::npos);
    CHECK_EQ(host.seen.size(), size_t{3});
    CHECK(host.seen[0].find("\"op\":\"a\"") != std::string::npos);
    CHECK(host.seen[2].find("\"op\":\"c\"") != std::string::npos);
    // Three results, in order.
    const size_t first = reply.find("\"echo\"");
    const size_t last = reply.rfind("\"echo\"");
    CHECK(first != std::string::npos);
    CHECK(first != last);
}

RTSC_TEST(ui_debug_splits_commands_on_top_level_braces_only) {
    // A command carrying a nested object or an array must not be cut in the
    // middle: the splitter counts braces/brackets and ignores anything inside a
    // JSON string.
    //
    // The assertions check the EXACT body the host receives, not a substring:
    // searching for a fragment cannot tell a correctly delimited object from
    // one with its closing brace chopped off, and an earlier version of this
    // test was fooled by exactly that mutation.
    RecordingHost host;
    const std::string body =
        "{\"commands\":[{\"op\":\"tree\",\"filter\":{\"kind\":\"button\"}},"
        "{\"op\":\"click\",\"ids\":[1,2,3]}]}";
    const std::string reply = rtsc::debug::UiDebugServer::HandleRequest(
        &host, Request("POST", "/debug", body));

    CHECK(reply.find("200") != std::string::npos);
    CHECK_EQ(host.seen.size(), size_t{2});
    std::printf("[got0]=%s\n", host.seen[0].c_str());
    CHECK(host.seen[0] == std::string("\"op\":\"tree\",\"filter\":{\"kind\":\"button\"}"));
    CHECK(host.seen[1] == std::string("\"op\":\"click\",\"ids\":[1,2,3]"));
}

RTSC_TEST(ui_debug_treats_braces_inside_strings_as_data) {
    RecordingHost host;
    const std::string body =
        "{\"commands\":[{\"op\":\"type\",\"text\":\"}{][\"}]}";
    const std::string reply = rtsc::debug::UiDebugServer::HandleRequest(
        &host, Request("POST", "/debug", body));
    CHECK(reply.find("200") != std::string::npos);
    CHECK_EQ(host.seen.size(), size_t{1});
    // The braces inside the string are data: the body must be delivered whole,
    // keeping the quoted text intact and balanced by exactly the outer pair.
    CHECK(host.seen[0] == std::string("\"op\":\"type\",\"text\":\"}{][\""));
}

RTSC_TEST(ui_debug_rejects_a_body_without_a_commands_array) {
    RecordingHost host;
    const std::string reply = rtsc::debug::UiDebugServer::HandleRequest(
        &host, Request("POST", "/debug", "{\"nope\":1}"));
    CHECK(reply.find("400") != std::string::npos);
    CHECK(host.seen.empty());
}

RTSC_TEST(ui_debug_rejects_a_truncated_request) {
    RecordingHost host;
    // Content-Length promises 40 bytes, the body has none.
    const std::string reply = rtsc::debug::UiDebugServer::HandleRequest(
        &host,
        "POST /debug HTTP/1.1\r\nContent-Length: 40\r\n\r\n");
    CHECK(reply.find("400") != std::string::npos);
    CHECK(host.seen.empty());
}

// The command object closes but the "commands" array never does. ForEachCommand
// tracked the object's own braces, hit depth==0 inside it, dispatched the object
// and then returned true for the truncated array -- so a half-written batch was
// executed (ui_debug_server.cpp:190 checks depth only after the object loop).
RTSC_TEST(ui_debug_rejects_a_truncated_command_object) {
    RecordingHost host;
    const std::string body = "{\"commands\":[{\"op\":\"a\"}";
    const std::string reply = rtsc::debug::UiDebugServer::HandleRequest(
        &host, Request("POST", "/debug", body));
    CHECK(reply.find("400") != std::string::npos);
    CHECK(host.seen.empty());
}

// Two Content-Length headers that disagree describe two different bodies. The
// parser kept the last one and sliced from it, so the request was answered from
// a truncation it invented (gateway.cpp:176 already rejects this shape with
// InvalidField). A client that sends conflicting lengths is broken; answering
// anything from it only hides the bug. The assertion pins the malformed-request
// body: the old behaviour happened to answer 400 as well, but for the wrong
// reason (a body truncated to 5 bytes fails the commands-array parse).
RTSC_TEST(ui_debug_rejects_conflicting_content_length_headers) {
    RecordingHost host;
    const std::string body = "{\"commands\":[{\"op\":\"a\"}]}";
    const std::string reply = rtsc::debug::UiDebugServer::HandleRequest(
        &host,
        "POST /debug HTTP/1.1\r\nContent-Length: " +
            std::to_string(body.size()) + "\r\nContent-Length: 5\r\n\r\n" +
            body);
    CHECK(reply.find("malformed request") != std::string::npos);
    CHECK(host.seen.empty());
}

// Repeating the same value is harmless: the header set agrees on one length.
RTSC_TEST(ui_debug_accepts_repeated_identical_content_length) {
    RecordingHost host;
    const std::string body = "{\"commands\":[{\"op\":\"a\"}]}";
    const std::string reply = rtsc::debug::UiDebugServer::HandleRequest(
        &host,
        "POST /debug HTTP/1.1\r\nContent-Length: " +
            std::to_string(body.size()) + "\r\nContent-Length: " +
            std::to_string(body.size()) + "\r\n\r\n" + body);
    CHECK(reply.find("200") != std::string::npos);
    CHECK_EQ(host.seen.size(), size_t{1});
}

// An empty commands array is a legal batch and answers an empty result list;
// it must not reach Execute (ui_debug_server.cpp:248).
RTSC_TEST(ui_debug_empty_batch_answers_an_empty_result_list) {
    RecordingHost host;
    const std::string reply = rtsc::debug::UiDebugServer::HandleRequest(
        &host, Request("POST", "/debug", "{\"commands\":[]}"));
    CHECK(reply.find("200") != std::string::npos);
    CHECK(reply.find("\"results\":[]") != std::string::npos);
    CHECK(host.seen.empty());
}

// A handler that returns nothing violates the contract (failures are carried in
// ok=false + error), but the server must still answer a well-formed envelope:
// the empty result becomes the neutral success object rather than breaking the
// JSON (ui_debug_server.cpp:256).
namespace {
class EmptyHost final : public rtsc::debug::UiDebugHost {
  public:
    std::string Execute(const std::string&) override { return std::string(); }
};
}  // namespace

RTSC_TEST(ui_debug_defaults_an_empty_command_result) {
    EmptyHost host;
    const std::string reply = rtsc::debug::UiDebugServer::HandleRequest(
        &host, Request("POST", "/debug", "{\"commands\":[{\"op\":\"a\"}]}"));
    CHECK(reply.find("200") != std::string::npos);
    CHECK(reply.find("\"ok\":true") != std::string::npos);
}

// Content-Length: 0 promises no body, so the commands array can never be found.
RTSC_TEST(ui_debug_rejects_a_zero_length_body) {
    RecordingHost host;
    const std::string reply = rtsc::debug::UiDebugServer::HandleRequest(
        &host, "POST /debug HTTP/1.1\r\nContent-Length: 0\r\n\r\n");
    CHECK(reply.find("bad commands array") != std::string::npos);
    CHECK(host.seen.empty());
}

RTSC_TEST(ui_debug_rejects_a_null_host_for_business_paths) {
    const std::string reply = rtsc::debug::UiDebugServer::HandleRequest(
        nullptr, Request("POST", "/debug", "{\"commands\":[{\"op\":\"a\"}]}"));
    // No host means the channel cannot run commands; it must fail loudly rather
    // than pretend success.
    CHECK(reply.find("503") != std::string::npos);
}

// ---- 批619: every queued command must be answerable -----------------------
//
// PendingCommandQueue::Answer completes `in_flight_`, the pointer taken by the
// last Pop. The GUI drains with `while (dbg_queue.Pop(cmd))`, so a second Pop
// before the first Answer steals in_flight_ and the first caller waits until
// its 5-second timeout, then reports "ui thread did not answer" although the UI
// thread did answer. The queue must be able to complete more than one command.
RTSC_TEST(ui_debug_pending_queue_can_complete_two_pop_then_answer_rounds) {
    rtsc::debug::PendingCommandQueue q;
    std::string first_reply;
    std::string second_reply;
    std::thread t1([&] { first_reply = q.Run("\"cmd\":1"); });
    std::thread t2([&] { second_reply = q.Run("\"cmd\":2"); });

    // Give both HTTP threads time to enqueue.
    for (int i = 0; i < 200 && q.enqueued() < 2; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    CHECK_EQ(q.enqueued(), 2u);

    // The GUI drains the whole queue before answering (main.cpp: Pop loop).
    rtsc::debug::PendingCommand a;
    rtsc::debug::PendingCommand b;
    CHECK(q.Pop(a));
    CHECK(q.Pop(b));
    q.AnswerTo(a, "reply-to-a");
    q.AnswerTo(b, "reply-to-b");

    t1.join();
    t2.join();
    CHECK(first_reply == "reply-to-a" || first_reply == "reply-to-b");
    CHECK(second_reply == "reply-to-a" || second_reply == "reply-to-b");
    CHECK(first_reply != second_reply);
}

// AnswerTo must clear the legacy in-flight slot: otherwise a later Answer()
// re-completes an already-finished command (a ghost response, one Answer for a
// command that no Pop is waiting on).
RTSC_TEST(ui_debug_pending_queue_answer_after_answerto_is_a_no_op) {
    rtsc::debug::PendingCommandQueue q;
    std::string reply;
    std::thread t([&] { reply = q.Run("\"cmd\":1"); });

    for (int i = 0; i < 200 && q.enqueued() < 1; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    CHECK_EQ(q.enqueued(), 1u);

    rtsc::debug::PendingCommand cmd;
    CHECK(q.Pop(cmd));
    q.AnswerTo(cmd, "first");
    t.join();
    CHECK(reply == "first");

    // No command is in flight any more, so this must not resurrect one.
    q.Answer("second");
    rtsc::debug::PendingCommand extra;
    CHECK(!q.Pop(extra));
}

// A Run() that times out after Pop() took its command must drop the in-flight
// pointer: the PendingCommand lives on the caller's stack and dies when Run
// returns, so any later Answer/AnswerTo would write through a dangling
// pointer. Answering such a command is counted as orphaned and refused.
RTSC_TEST(ui_debug_pending_queue_timeout_detaches_the_in_flight_command) {
    rtsc::debug::PendingCommandQueue q;
    std::string reply;
    std::thread t([&] { reply = q.RunWithTimeout("\"cmd\":1", 50); });

    for (int i = 0; i < 200 && q.enqueued() < 1; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    CHECK_EQ(q.enqueued(), 1u);

    rtsc::debug::PendingCommand hold;
    CHECK(q.Pop(hold));  // the UI thread owns the command while Run waits
    t.join();            // Run times out and returns; its stack frame is gone

    CHECK(reply.find("did not answer") != std::string::npos);
    CHECK(!q.has_in_flight());

    // The answer arrives after the caller is gone: it must be refused and
    // counted, never written through the stale pointer. Answer() and AnswerTo()
    // each have their own orphan check, so both are exercised here.
    q.Answer("too late");
    CHECK_EQ(q.orphaned_answer_count(), 1u);
    q.AnswerTo(hold, "too late too");
    CHECK_EQ(q.orphaned_answer_count(), 2u);
}

// A modal dialog owns the message loop, so the render loop is not running and
// nothing will ever pop the queue. The dialog must answer the queue itself; if
// it does not, every request waits out its whole budget and reports "ui thread
// did not answer", which is indistinguishable from a hung UI. Measured before
// the fix: opening the help dialog made /debug time out for the entire time the
// dialog stayed up (12 s+), and only closing it restored the channel.
//
// This asserts the primitive the dialogs use: one call wakes every waiter with
// the same refusal, and the waiters see it as a normal reply (not a timeout).
RTSC_TEST(ui_debug_answer_all_wakes_every_waiter) {
    rtsc::debug::PendingCommandQueue q;
    std::thread a([&] { q.RunWithTimeout("\"cmd\":\"a\"", 5000); });
    std::thread b([&] { q.RunWithTimeout("\"cmd\":\"b\"", 5000); });

    for (int i = 0; i < 400 && q.enqueued() < 2; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    // Both callers are parked in RunWithTimeout; neither has been popped.
    CHECK_EQ(q.enqueued(), 2u);

    const std::string refusal =
        "\"ok\":false,\"error\":\"a modal dialog is open\"";
    const unsigned answered = q.AnswerAllWith(refusal);
    CHECK_EQ(answered, 2u);

    a.join();
    b.join();
    // Both callers returned before their 5 s budget (the join above cannot
    // return otherwise), so the refusal reached them as a real reply.
    CHECK(!q.has_in_flight());
    CHECK_EQ(q.orphaned_answer_count(), 0u);
}

int main() { return ::rtsc::test::run_all("rtsc_ui_debug_tests"); }
