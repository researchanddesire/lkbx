#pragma once

#include <cstddef>
#include <cstdio>

#include "../constants/strings.h"
#include "LockboxDuration.h"

// The Lock Timer dial's label: the count and its unit, singular for a count of
// one ("1 minute", "1 day", "1 year") and plural otherwise ("0 seconds",
// "2 hours"). The dial opened at "1 minutes" (rad-app#3397).
namespace timerDial {

inline const char *unitSuffix(lockbox::security::DurationUnit unit, int count) {
    using lockbox::security::DurationUnit;
    const bool one = count == 1;
    switch (unit) {
        case DurationUnit::Seconds:
            return one ? Str::Time::SUFFIX_SECOND : Str::Time::SUFFIX_SECONDS;
        case DurationUnit::Minutes:
            return one ? Str::Time::SUFFIX_MINUTE : Str::Time::SUFFIX_MINUTES;
        case DurationUnit::Hours:
            return one ? Str::Time::SUFFIX_HOUR : Str::Time::SUFFIX_HOURS;
        case DurationUnit::Days:
            return one ? Str::Time::SUFFIX_DAY : Str::Time::SUFFIX_DAYS;
        case DurationUnit::Weeks:
            return one ? Str::Time::SUFFIX_WEEK : Str::Time::SUFFIX_WEEKS;
        case DurationUnit::Months:
            return one ? Str::Time::SUFFIX_MONTH : Str::Time::SUFFIX_MONTHS;
        case DurationUnit::Years:
            return one ? Str::Time::SUFFIX_YEAR : Str::Time::SUFFIX_YEARS;
    }
    return "";
}

inline void formatLabel(char *out, size_t size, int count,
                        lockbox::security::DurationUnit unit) {
    snprintf(out, size, "%d%s", count, unitSuffix(unit, count));
}

}  // namespace timerDial
