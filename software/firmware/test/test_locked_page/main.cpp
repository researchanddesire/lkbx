#include <unity.h>

#include <initializer_list>

#include "../../src/ui/lockedPage.h"

// rad-app#3417: a Chaster freeze that reached the box while its countdown
// page was up moved it to the held page ("locked.frozen"), but the screen
// kept the countdown's padlock. The freeze arrives on the task that received
// the sync, whose entry action waits 100 ms for the display, and the
// countdown task held the display for about that long while it drew the band
// the same sync had just started. The entry drew nothing and nothing drew it
// later: the countdown only repainted when the hold changed kind. And a band
// the countdown had worked out for the old page could land on the new one
// (the held time across the padlock after an unfreeze).

void setUp() {}
void tearDown() {}

namespace {

using lockedPage::Page;

// The box as the countdown task sees it: the state, the hold, which page
// drawLockedActions last recorded, and what is actually on the glass.
enum class State { TIMER, FROZEN, LOCK_MENU };

struct Box {
    State state = State::TIMER;
    bool freezeShown = false;
    bool unlockHold = false;
    bool displayBusy = false;  // the countdown task is drawing its band
    Page recorded = Page::LOCKED;
    Page screen = Page::LOCKED;
    int draws = 0;

    bool onTimerPage() const { return state == State::TIMER; }
    bool inFrozenState() const { return state == State::FROZEN; }

    // LKBX::paintLockedPage: the entry records NONE first, then draws if it
    // gets the display. The repaint draws only what paint() allows.
    bool paint(bool repaint) {
        if (!repaint) recorded = Page::NONE;
        if (displayBusy) return false;
        const lockedPage::Paint p = lockedPage::paint(
            repaint, onTimerPage(), inFrozenState(), unlockHold, recorded);
        if (!p.draw) return false;
        screen = p.page;
        recorded = p.page;
        ++draws;
        return true;
    }

    // A sync applied on another task: the state moves and the entry action
    // of the new page runs there.
    void enter(State next) {
        state = next;
        if (next != State::LOCK_MENU) paint(false);
    }

    // The band the countdown put on the glass last: none, the held time
    // (under a held page's heading) or the live time (above the padlock).
    enum class Band { NONE, HELD, LIVE } band = Band::NONE;

    // The end of a countdown pass: the band was worked out from settings read
    // earlier (heldBand) and is put on the screen only if it fits the page.
    bool blit(bool heldBand) {
        if (!lockedPage::bandFits(heldBand, recorded)) return false;
        band = heldBand ? Band::HELD : Band::LIVE;
        return true;
    }

    // One pass of LKBX::runUnlockTimer, with the display free again.
    void countdownPass() {
        displayBusy = false;
        if (lockedPage::needsRepaint(
                lockedPage::wanted(onTimerPage(),
                                   freezeShown && inFrozenState(), unlockHold),
                recorded)) {
            paint(true);
        }
    }
};

}  // namespace

void test_each_page_wants_what_its_entry_draws() {
    TEST_ASSERT_TRUE(Page::LOCKED == lockedPage::wanted(true, false, false));
    TEST_ASSERT_TRUE(Page::LOCKED == lockedPage::wanted(true, false, true));
    TEST_ASSERT_TRUE(Page::FROZEN == lockedPage::wanted(false, true, false));
    TEST_ASSERT_TRUE(Page::WAITING == lockedPage::wanted(false, true, true));
    // A held page whose hold is not shown yet (a hidden timer before its
    // deadline) is left by the countdown itself; menus and the other pages
    // draw themselves.
    TEST_ASSERT_TRUE(Page::NONE == lockedPage::wanted(false, false, false));
    TEST_ASSERT_TRUE(Page::NONE == lockedPage::wanted(false, false, true));

    for (bool hold : {false, true}) {
        TEST_ASSERT_TRUE(lockedPage::wanted(false, true, hold) ==
                         lockedPage::drawnFor(true, hold));
        TEST_ASSERT_TRUE(lockedPage::wanted(true, false, hold) ==
                         lockedPage::drawnFor(false, hold));
    }
}

void test_a_page_already_on_the_screen_is_not_drawn_again() {
    for (Page p : {Page::LOCKED, Page::FROZEN, Page::WAITING}) {
        TEST_ASSERT_FALSE(lockedPage::needsRepaint(p, p));
        TEST_ASSERT_TRUE(lockedPage::needsRepaint(p, Page::NONE));
    }
    TEST_ASSERT_FALSE(lockedPage::needsRepaint(Page::NONE, Page::NONE));
    TEST_ASSERT_FALSE(lockedPage::needsRepaint(Page::NONE, Page::FROZEN));
    TEST_ASSERT_TRUE(lockedPage::needsRepaint(Page::FROZEN, Page::LOCKED));
    TEST_ASSERT_TRUE(lockedPage::needsRepaint(Page::WAITING, Page::FROZEN));
    TEST_ASSERT_TRUE(lockedPage::needsRepaint(Page::FROZEN, Page::WAITING));
}

void test_an_entry_always_draws_and_a_repaint_only_what_is_missing() {
    // An entry draws its page whatever was recorded.
    for (Page on : {Page::NONE, Page::LOCKED, Page::FROZEN, Page::WAITING}) {
        lockedPage::Paint p = lockedPage::paint(false, false, true, false, on);
        TEST_ASSERT_TRUE(p.draw);
        TEST_ASSERT_TRUE(Page::FROZEN == p.page);
        p = lockedPage::paint(false, true, false, false, on);
        TEST_ASSERT_TRUE(p.draw);
        TEST_ASSERT_TRUE(Page::LOCKED == p.page);
    }
    // "locked" (no timer) has no countdown, but its entry draws the padlock.
    TEST_ASSERT_TRUE(lockedPage::paint(false, false, false, false, Page::NONE).draw);

    // A repaint draws what is missing...
    lockedPage::Paint p =
        lockedPage::paint(true, false, true, true, Page::FROZEN);
    TEST_ASSERT_TRUE(p.draw);
    TEST_ASSERT_TRUE(Page::WAITING == p.page);
    p = lockedPage::paint(true, true, false, false, Page::FROZEN);
    TEST_ASSERT_TRUE(p.draw);
    TEST_ASSERT_TRUE(Page::LOCKED == p.page);
    // ...but not a page an entry drew while it waited for the display...
    TEST_ASSERT_FALSE(lockedPage::paint(true, false, true, false, Page::FROZEN).draw);
    TEST_ASSERT_FALSE(lockedPage::paint(true, true, false, false, Page::LOCKED).draw);
    // ...and never over a page the box has moved to since it looked.
    p = lockedPage::paint(true, false, false, false, Page::NONE);
    TEST_ASSERT_FALSE(p.draw);
    TEST_ASSERT_TRUE(Page::NONE == p.page);
}

void test_a_freeze_that_lands_while_the_band_is_drawn_still_shows_the_held_page() {
    Box box;  // the countdown page, drawn
    // The sync stores the freeze and bumps the display version; the
    // countdown starts drawing its band while the sync moves the state.
    box.freezeShown = true;
    box.displayBusy = true;
    box.enter(State::FROZEN);
    TEST_ASSERT_TRUE(Page::LOCKED == box.screen);  // what the rig showed
    TEST_ASSERT_TRUE(Page::NONE == box.recorded);

    box.countdownPass();
    TEST_ASSERT_TRUE(Page::FROZEN == box.screen);
    TEST_ASSERT_EQUAL(1, box.draws);

    // A held page is static: later passes leave it alone.
    for (int i = 0; i < 10; i++) box.countdownPass();
    TEST_ASSERT_EQUAL(1, box.draws);

    // The freeze turns into "Waiting for Chaster" without leaving the page.
    box.unlockHold = true;
    box.countdownPass();
    TEST_ASSERT_TRUE(Page::WAITING == box.screen);
    TEST_ASSERT_EQUAL(2, box.draws);
}

void test_an_unfreeze_that_lands_while_the_band_is_drawn_still_shows_the_padlock() {
    Box box;
    box.state = State::FROZEN;
    box.freezeShown = true;
    box.recorded = box.screen = Page::FROZEN;

    box.freezeShown = false;
    box.displayBusy = true;
    box.enter(State::TIMER);
    TEST_ASSERT_TRUE(Page::FROZEN == box.screen);

    box.countdownPass();
    TEST_ASSERT_TRUE(Page::LOCKED == box.screen);
    box.countdownPass();
    TEST_ASSERT_EQUAL(1, box.draws);
}

void test_an_entry_that_gets_the_display_draws_once() {
    Box box;
    box.freezeShown = true;
    box.enter(State::FROZEN);
    TEST_ASSERT_TRUE(Page::FROZEN == box.screen);
    box.countdownPass();
    box.countdownPass();
    TEST_ASSERT_EQUAL(1, box.draws);
}

void test_a_band_fits_only_the_page_it_was_worked_out_for() {
    TEST_ASSERT_TRUE(lockedPage::bandFits(true, Page::FROZEN));
    TEST_ASSERT_TRUE(lockedPage::bandFits(true, Page::WAITING));
    TEST_ASSERT_FALSE(lockedPage::bandFits(true, Page::LOCKED));
    TEST_ASSERT_FALSE(lockedPage::bandFits(true, Page::NONE));
    TEST_ASSERT_TRUE(lockedPage::bandFits(false, Page::LOCKED));
    TEST_ASSERT_FALSE(lockedPage::bandFits(false, Page::FROZEN));
    TEST_ASSERT_FALSE(lockedPage::bandFits(false, Page::WAITING));
    TEST_ASSERT_FALSE(lockedPage::bandFits(false, Page::NONE));
}

void test_an_unfreeze_does_not_keep_the_held_time_over_the_padlock() {
    // The held page is up and the countdown has worked out its held band
    // from the settings it read before the sync.
    Box box;
    box.state = State::FROZEN;
    box.freezeShown = true;
    box.recorded = box.screen = Page::FROZEN;
    const bool staleHeldBand = box.freezeShown;

    // The unfreeze lands on another task, whose entry gets the display.
    box.freezeShown = false;
    box.enter(State::TIMER);
    TEST_ASSERT_TRUE(Page::LOCKED == box.screen);

    // The stale held band is not put across the padlock's shackle...
    TEST_ASSERT_FALSE(box.blit(staleHeldBand));
    TEST_ASSERT_TRUE(Box::Band::NONE == box.band);
    // ...and the next pass, with the settings read again, draws the time.
    box.countdownPass();
    TEST_ASSERT_TRUE(box.blit(box.freezeShown));
    TEST_ASSERT_TRUE(Box::Band::LIVE == box.band);
}

void test_a_freeze_does_not_put_the_live_time_over_the_heading() {
    Box box;  // the countdown page with its live band worked out
    const bool staleHeldBand = box.freezeShown;
    box.freezeShown = true;
    box.enter(State::FROZEN);
    TEST_ASSERT_FALSE(box.blit(staleHeldBand));
    box.countdownPass();
    TEST_ASSERT_TRUE(box.blit(box.freezeShown));
    TEST_ASSERT_TRUE(Box::Band::HELD == box.band);
}

void test_no_band_before_the_page_is_drawn() {
    Box box;
    box.freezeShown = true;
    box.displayBusy = true;
    box.enter(State::FROZEN);  // the entry missed the display
    TEST_ASSERT_FALSE(box.blit(true));
    box.countdownPass();  // the repaint comes first in the pass
    TEST_ASSERT_TRUE(box.blit(true));
}

void test_the_lock_menu_is_never_covered() {
    Box box;
    box.state = State::FROZEN;
    box.freezeShown = true;
    box.recorded = box.screen = Page::NONE;  // the entry missed the display

    // The wearer opens the lock menu before the countdown's next pass.
    box.enter(State::LOCK_MENU);
    box.countdownPass();
    TEST_ASSERT_EQUAL(0, box.draws);

    // Back on the held page, its entry draws it.
    box.enter(State::FROZEN);
    TEST_ASSERT_TRUE(Page::FROZEN == box.screen);
    TEST_ASSERT_EQUAL(1, box.draws);
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_each_page_wants_what_its_entry_draws);
    RUN_TEST(test_a_page_already_on_the_screen_is_not_drawn_again);
    RUN_TEST(test_an_entry_always_draws_and_a_repaint_only_what_is_missing);
    RUN_TEST(test_a_freeze_that_lands_while_the_band_is_drawn_still_shows_the_held_page);
    RUN_TEST(test_an_unfreeze_that_lands_while_the_band_is_drawn_still_shows_the_padlock);
    RUN_TEST(test_an_entry_that_gets_the_display_draws_once);
    RUN_TEST(test_the_lock_menu_is_never_covered);
    RUN_TEST(test_a_band_fits_only_the_page_it_was_worked_out_for);
    RUN_TEST(test_an_unfreeze_does_not_keep_the_held_time_over_the_padlock);
    RUN_TEST(test_a_freeze_does_not_put_the_live_time_over_the_heading);
    RUN_TEST(test_no_band_before_the_page_is_drawn);
    return UNITY_END();
}
