#pragma once

#include <cstddef>

// The queue of the USB console in rig builds (board.cpp).
constexpr size_t kRadHilConsoleBytes = 2048;

// Observe normal application work. These functions do not advance state,
// suppress updates, actuate hardware, or alter persistent settings.
void radHilStart();
void radHilProgress(bool idleAndReady);
