#pragma once
#include <cstdint>
#include <sys/time.h>

// The application clock. Only the TLS bootstrap below sets it, from the
// dashboard's verified HTTPS time: there is deliberately no general setter.
// Bluetooth clients, SNTP and stored values never move it
// (software/scripts/test_clock_sources.py).
int lockboxGetTimeOfDay(struct timeval* tv, void* timezone = nullptr);
time_t lockboxTime(time_t* out = nullptr);
// The first thing at every start, before anything reads the clock. The system
// clock runs on through a restart, with the hint of a time check that was cut
// short still on it. This puts the box's own clock back, as if there had been
// no check.
void settleClockAfterRestart();
void clearNetworkTimeHint();
uint64_t networkTimeHintMs();
bool beginTlsClockBootstrap(uint64_t hintMs);
// A zero value restores the application's clock plus monotonic elapsed time.
bool finishTlsClockBootstrap(uint64_t authenticatedTimeMs);

// One shared transaction spans SNTP setup, TLS bootstrap, and local deadline
// correction. Concurrent callers skip their attempt without resetting the
// in-flight caller's correction snapshot.
class NetworkTimeTransaction {
 public:
    NetworkTimeTransaction();
    ~NetworkTimeTransaction();
    NetworkTimeTransaction(const NetworkTimeTransaction&) = delete;
    NetworkTimeTransaction& operator=(const NetworkTimeTransaction&) = delete;
    explicit operator bool() const { return acquired_; }
 private:
    bool acquired_ = false;
};
