#ifndef LOCKBOX_NEW_VERSION_H
#define LOCKBOX_NEW_VERSION_H

// A version that an update has put on the box has to show that it runs here:
// three crashes within its first two minutes, and the version before it starts
// again (rules in utils/versionTrial.h).
namespace newVersion {

    // Right after the clock in setup(), before anything that can crash. Counts
    // the last run's crash, or goes back to the version before, which restarts
    // the box.
    void begin();

    // The box is about to restart itself because its start failed.
    void startFailed();

    // Ends the trial once the version has run for two minutes, and is true in
    // the pass that does. Called in every pass of the activity log task.
    bool service();

    // This version has just installed an update, so it is the one to come back
    // to.
    void installedUpdate();

    // The box may still go back to the version before: nothing may be done
    // that the version before can't live with.
    bool onTrial();

}  // namespace newVersion

#endif  // LOCKBOX_NEW_VERSION_H
