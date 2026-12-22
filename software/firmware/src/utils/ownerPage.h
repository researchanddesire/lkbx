#ifndef LOCKBOX_OWNER_PAGE_H
#define LOCKBOX_OWNER_PAGE_H

#include <stdint.h>

#include <atomic>

#include "OwnerClaim.h"

// What the page of an app that asks to control the box shows ("ownerClaim",
// state/OwnerTransitions.inc). It follows the claim (OwnerClaim.h): the
// question, then the wait for the app to confirm its key, then how it ended.
//
// No Arduino dependencies, so it is unit-tested on the host
// (test_owner_claim).

namespace ownerPage {

enum class Page : uint8_t {
    CLOSED,   // nothing to show: the page leaves
    ASKING,   // "Let <app> control this Lockbox?"
    WAITING,  // allowed; the app has not confirmed yet
    DONE,     // the app controls the box
    FAILED,   // the app never confirmed: there is still no owner
};

// The page that belongs on the screen, after `shown`. A question that was
// refused, or that nobody answered, closes the page: there is nothing to say
// to someone who is not there. Once someone has said yes, the page stays until
// a button is pressed.
inline Page next(Page shown, lockbox::owner::Claim::State claim,
                 bool hasOwner) {
    using State = lockbox::owner::Claim::State;
    if (claim == State::WAITING) return Page::ASKING;
    if (claim == State::READY || claim == State::STORING) return Page::WAITING;
    switch (shown) {
        case Page::WAITING: return hasOwner ? Page::DONE : Page::FAILED;
        // The app gave the box up again.
        case Page::DONE: return hasOwner ? Page::DONE : Page::CLOSED;
        case Page::FAILED: return Page::FAILED;
        case Page::CLOSED:
        case Page::ASKING: return Page::CLOSED;
    }
    return Page::CLOSED;
}

// Whether the page is only waiting to be read, so a press leaves it.
inline bool isOver(Page page) {
    return page == Page::DONE || page == Page::FAILED;
}

// What is on the screen, and as of which change of the claim. The delay task
// asks whether it is out of date while another task may be drawing it.
class Screen {
 public:
    Page page() const { return page_; }

    // The page was entered: nothing of it is on the screen yet.
    void open() { page_ = Page::CLOSED; }

    void drew(Page page, uint32_t revision) {
        revision_ = revision;
        page_ = page;
    }

    // Also while the page was never drawn, because the display was busy.
    bool isOutOfDate(uint32_t revision) const {
        return page_ == Page::CLOSED || revision_ != revision;
    }

 private:
    std::atomic<Page> page_{Page::CLOSED};
    std::atomic<uint32_t> revision_{0};
};

}  // namespace ownerPage

#endif  // LOCKBOX_OWNER_PAGE_H
