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


class TheDashboardsWord(unittest.TestCase):
    """While the owner's session holds the box nothing the dashboard says is
    applied (utils/ownerSession.h)."""

    def test_a_sync_is_ignored(self):
        text = read("services/helpers/initMQTT.h")
        sync = block(text, "if (message.type == MessageType::SYNC)")
        held = sync.index("if (ownersSession)")
        self.assertIn("return;", block(sync, "if (ownersSession)"))
        # Also a clear, and before anything is stored or moved.
        for later in ("Str::Json::CLEAR", "clearState()", "saveState(",
                      "process_event("):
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
        self.assertIn("return o.offerShown && acceptOfferedLockSession();",
                      block(table, "auto acceptShownOffer ="))
        page = block(read("state/LKBX.BasicPages.cpp"),
                     "void LKBX::drawAcceptLock(")
        self.assertIn("offerShown = drawNotice(", block(page, "if (byOwner)"))
        # Drawn again until it is.
        self.assertIn(
            '!(sm->is("acceptLock"_s) && offerShown)',
            block(read("state/LKBX.acceptLock.cpp"),
                  "void LKBX::checkOfferedLock("))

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


if __name__ == "__main__":
    unittest.main()
