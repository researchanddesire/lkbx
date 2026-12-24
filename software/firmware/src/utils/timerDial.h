#pragma once

#include <iterator>

#include "LockboxDuration.h"

// The Lock Timer dial: the time each of its positions stands for, from the
// shortest lock up. Every position is a longer time than the one before it,
// also where the unit changes. The seconds used to run on to 119 below the
// first minute, so one step down from "1 minute", where the page opens, read
// "119 seconds", and 29 days stood below 4 weeks.
namespace timerDial {

using lockbox::security::DurationUnit;

// A unit's stretch of the dial: the counts it runs through.
struct Stretch {
    DurationUnit unit;
    int from;
    int to;
    constexpr int steps() const { return to - from + 1; }
};

constexpr Stretch kStretches[] = {
    {DurationUnit::Seconds, 30, 59}, {DurationUnit::Minutes, 1, 119},
    {DurationUnit::Hours, 2, 23},    {DurationUnit::Days, 1, 27},
    {DurationUnit::Weeks, 4, 7},     {DurationUnit::Months, 2, 11},
    {DurationUnit::Years, 1, 1000},
};

constexpr int countPositions() {
    int count = 0;
    for (const Stretch &stretch : kStretches) count += stretch.steps();
    return count;
}

constexpr int kPositions = countPositions();
constexpr int kLastPosition = kPositions - 1;

// The page opens at 1 minute.
constexpr int kOpensAt = kStretches[0].steps();

struct Step {
    int count;
    DurationUnit unit;
    // The place of this step in its unit's stretch, for the arc.
    int index;
    int steps;
};

constexpr Step at(int position) {
    if (position < 0) position = 0;
    for (const Stretch &stretch : kStretches) {
        if (position < stretch.steps())
            return {stretch.from + position, stretch.unit, position,
                    stretch.steps()};
        position -= stretch.steps();
    }
    const Stretch &last = kStretches[std::size(kStretches) - 1];
    return {last.to, last.unit, last.steps() - 1, last.steps()};
}

}  // namespace timerDial
