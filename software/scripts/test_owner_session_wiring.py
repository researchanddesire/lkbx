#!/usr/bin/env python3
"""Check that the box keeps to whoever started its session.

A session the owner's app started (services/ownerSession.h) is only changed by
the owner and the wearer. The rules are unit-tested in test/test_owner_session
and the storage in test_owner_session_store.py. The places that have to ask them
need the device toolchain, so these checks read their source: everywhere the
dashboard's word reaches the box, the reports the box sends, the page of the
offer and the ends of a session.
"""
import re
import unittest
from pathlib import Path

SOURCE = Path(__file__).resolve().parents[1] / "firmware" / "src"


def read(name):
    return (SOURCE / name).read_text(encoding="utf-8")


def block(text, signature):
    """The braces that follow `signature`."""
    opening = text.index("{", text.index(signature))
    depth = 0
    for index in range(opening, len(text)):
        depth += {"{": 1, "}": -1}.get(text[index], 0)
        if depth == 0:
            return text[opening:index + 1]
    raise AssertionError(f"unterminated body for {signature}")


def taken_sync():
    """What the box does with a sync it takes. The block of the same name before
    it only drops one that a newer sync has overtaken (utils/syncOrder.h)."""
    text = read("services/helpers/initMQTT.h")
    lit = text.index("setNotIdle(Str::Input::MQTT_DATA);")
    return block(text[lit:], "if (message.type == MessageType::SYNC)")


class TheDashboardsWord(unittest.TestCase):
    """While the owner's session holds the box nothing the dashboard says is
    applied (utils/ownerSession.h)."""

    def test_a_sync_is_ignored(self):
        sync = taken_sync()
        held = sync.index("if (ownersSession)")
        self.assertIn("return;", block(sync, "if (ownersSession)"))
        # Also a clear, and before anything is stored or handed to the delay
        # task, which moves the paddle (utils/syncHandover.h).
        for later in ("Str::Json::CLEAR", "clearState()", "saveState(",
                      "handOver("):
            self.assertLess(held, sync.index(later), later)

    def test_the_state_read_is_ignored(self):
        body = block(read("utils/syncState.h"),
                     "static SyncResult applySessionResponse(")
        held = body.index("if (ownerSession::holds())")
        for later in ("clearState()", "saveState("):
            self.assertLess(held, body.index(later), later)

    def test_the_start_goes_on_with_the_session_it_holds(self):
        text = read("state/LKBX.wifi.cpp")
        self.assertRegex(
            text,
            r"keepsLocalSession =\s*keepsLocalSession \|\| "
            r"ownerSession::holdsLocked\(\);")

    def test_nothing_else_can_store_a_session_over_it(self):
        """The two functions every other way ends in. Not for the moment
        either until what is left of it has gone."""
        text = read("utils/syncState.h")
        for name in ("static SyncResult clearState(", "static SyncResult saveState("):
            body = block(text, name)
            held = body.index("ownerSession::storedLocked()")
            taken = body.index("xSemaphoreTake(preferencesMutex")
            self.assertLess(taken, held, name)
            for change in ("preferences.put", "preferences.clear(",
                           "preferences.remove("):
                if change in body:
                    self.assertLess(held, body.index(change), name)


    def test_a_clear_that_could_not_be_done_opens_nothing(self):
        """Without the settings nobody has looked whose session it is. So the
        box stays as it is and asks the dashboard again."""
        clear = block(read("utils/syncState.h"),
                      "static SyncResult clearState(")
        self.assertIn(
            "return SyncResult::FAILED;",
            block(clear, "if (xSemaphoreTake(preferencesMutex"))
        sync = taken_sync()
        self.assertIn("const SyncResult cleared = clearState();", sync)
        failed = block(sync, "if (cleared == SyncResult::FAILED)")
        self.assertIn("confirmServerClear();", failed)
        self.assertNotIn("handOver(", failed)
        self.assertIn("handOver(SyncEffect::MOTOR_UNLOCK);",
                      block(sync, "if (cleared == SyncResult::UNLOCKED &&"))
        answer = block(read("utils/syncState.h"),
                       "static SyncResult applySessionResponse(")
        self.assertRegex(
            answer,
            r"const SyncResult result = clearState\(\);\s*"
            r"if \(outcome && result == SyncResult::UNLOCKED\)")


class TheReports(unittest.TestCase):
    def test_a_report_never_names_the_owners_session(self):
        """The dashboard does not know it, and an empty id would stand for the
        session the dashboard has for this box."""
        text = read("utils/syncState.h")
        helper = block(text, "inline void reportOwnerSessionLocked(")
        told = helper.index("doc[Str::Json::IN_USE_BY] = report.inUseBy;")
        others = helper.index("if (!report.owners) return;")
        self.assertLess(told, others)
        self.assertLess(others, helper.index(
            "doc[Str::Json::SESSION_ID] = ownerSession::kNotTheDashboards;"))
        for date in ("BREAK_LAST", "BREAK_START", "LOCK_START", "LOCK_END"):
            self.assertIn(f"doc.remove(Str::Json::{date});", helper)
        for name in ("createStateMessage(", "createActivityLogMessage("):
            body = block(text, f"static String {name}")
            self.assertIn("reportOwnerSessionLocked(", body, name)

    def test_the_answer_to_an_offer_stays_between_the_box_and_its_owner(self):
        body = block(read("state/LKBX.acceptLock.cpp"),
                     "void LKBX::checkOfferedLock(")
        owners = body.index("if (byOwner)")
        self.assertIn("return;", block(body, "if (byOwner)"))
        self.assertLess(owners, body.index("sendMessage("))
        self.assertLess(owners, body.index("repeatDecisionReport("))


class TheOffer(unittest.TestCase):
    def test_only_an_offer_on_the_screen_is_accepted(self):
        """It says whether the wearer can open the box in an emergency."""
        table = read("state/LKBX.h")
        self.assertEqual(
            re.findall(r'"acceptLock"_s \+ buttonPress\[(\w+)\]', table),
            ["acceptShownOffer"])
        self.assertRegex(
            block(table, "auto acceptShownOffer ="),
            r"return offerReadable\(o\.offerShownMs, millis\(\)\) &&\s*"
            r"acceptOfferedLockSession\(\);")
        page = block(read("state/LKBX.BasicPages.cpp"),
                     "void LKBX::drawAcceptLock(")
        self.assertRegex(
            block(page, "if (byOwner)"),
            r"const bool shown = drawNotice\([^;]*;\s*"
            r"offerShownMs = offerShownAt\(shown, millis\(\)\);")
        # Drawn again until it is.
        self.assertIn(
            '!(sm->is("acceptLock"_s) && offerShownMs != 0)',
            block(read("state/LKBX.acceptLock.cpp"),
                  "void LKBX::checkOfferedLock("))

    def test_an_offer_waits_until_it_can_have_been_read(self):
        """The page can come up under a finger that is already on its way down,
        and it may be about a week without emergency unlock. The question of a
        new owner takes a yes only after a second on the screen for the same
        reason (Claim::kReadMs, lib/LockboxSecurity/src/OwnerClaim.h). An offer
        that replaces another one has to be read again too."""
        rule = block(read("state/LKBX.h"), "auto acceptShownOffer =")
        self.assertRegex(rule, r"kReadMs|[sS]hownMs|[rR]eadable|millis\(\)")

    def test_the_owners_offer_has_its_own_way_to_be_accepted(self):
        body = block(read("state/Actions.h"), "auto acceptOfferedLockSession =")
        self.assertRegex(
            body,
            r"^\{\s*if \(ownerSession::holds\(\)\) return ownerSession::accept\(\);")


class TheEnd(unittest.TestCase):
    def test_an_emergency_unlock_is_noted_before_the_box_opens(self):
        action = block(read("state/LKBX.h"), "auto emergencyUnlockAction =")
        noted = action.index("ownerSession::end(ownerSession::End::EMERGENCY)")
        self.assertLess(noted, action.index("clearLocalPlay()"))
        self.assertLess(noted, action.index("motor.unlock()"))

    def test_the_end_of_the_time_is_noted_before_the_session_is_finished(self):
        body = block(read("state/Actions.h"), "inline void finishNaturalUnlock(")
        self.assertLess(
            body.index("ownerSession::endLocked(ownerSession::End::TIMER)"),
            body.index("Str::Protocol::COMPLETED"))

    def test_an_open_paddle_settles_an_unlock(self):
        check = block(read("state/LKBX.cpp"), "void LKBX::startPreflight() const")
        self.assertIn("ownerSession::paddleOpened();", check)

    def test_a_removed_owner_leaves_no_session_behind(self):
        body = block(read("services/owner.cpp"), "bool erase(")
        self.assertLess(body.index("ownerSession::dropLocked()"),
                        body.index("preferences.remove(Keys::Owner::key)"))


class TheStart(unittest.TestCase):
    def test_the_session_is_settled_before_anything_can_change_it(self):
        body = block(read("services/board.cpp"), "void initServices(")
        checked = body.index("ownerSession::checkAtStart()")
        self.assertLess(body.index("boxOwner::load()"), checked)
        self.assertLess(checked, body.index("initNimble("))

    def test_an_owner_key_that_is_gone_leaves_the_wearer_a_way_out(self):
        """No app can sign for such a box, so nobody can open it from afar."""
        body = block(read("services/owner.cpp"), "void load(")
        self.assertIn(
            "if (!read) ownerSession::allowEmergencyUnlockLocked();",
            body)


if __name__ == "__main__":
    unittest.main()
