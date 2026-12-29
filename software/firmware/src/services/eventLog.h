#ifndef LOCKBOX_EVENT_LOG_H
#define LOCKBOX_EVENT_LOG_H

#include <LockboxEventLog.h>

#include <cstddef>
#include <cstdint>

// The box's record of when it locked, opened, took a break or was opened with
// the emergency unlock, read over Bluetooth as `lockbox.events`
// (lib/LockboxEventLog/README.md). Kept in NVS namespace `events`.
//
// The state machine reports what the box settled in: the check after every
// movement (LKBX::startPreflight), the unlocked home page, the offer page,
// the break entry and the emergency unlock. The log writes an event only when
// that is a change, so the checks a restart or the dashboard repeat write
// nothing.
//
// Call these from state machine actions or from code that does not hold the
// preferences mutex: they take it.
namespace eventLog {

using lockbox::events::EventSource;

// The calling task acts for `source` while the scope lives, for events it
// sends to the state machine.
class SourceScope {
 public:
    explicit SourceScope(EventSource source);
    ~SourceScope();
    SourceScope(const SourceScope &) = delete;
    SourceScope &operator=(const SourceScope &) = delete;

 private:
    EventSource previous_;
};

// Sets the calling task's source until it is set again. A task that ends
// must set it back to unknown (or close its SourceScope) before vTaskDelete,
// or a later task that reuses its handle would inherit it.
void setTaskSource(EventSource source);

// The box is entering its locking pages to move the paddle: the check that
// follows takes the calling task's source.
void noteMotorCommand();

// What the box settled in.
void observeLocked(bool timed);
void observeOpen();
// observeOpen, but only while the paddle sensors read open (a page that
// stands for an open box, not a check that confirmed it).
void observeOpenPaddle();
void observeBreak();
void recordEmergency();

// One page of the log as JSON (LockboxEventLog.h, EventLog::page). False when
// the preferences stayed busy or the log could not be read.
bool readPage(std::uint32_t after, std::size_t limit, char *out,
              std::size_t size);

// The number of the newest event. 0 when there is none, or when the log could
// not be read.
std::uint32_t newestEvent();

}  // namespace eventLog

#endif  // LOCKBOX_EVENT_LOG_H
