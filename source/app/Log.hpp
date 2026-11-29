#pragma once

// A small diagnostic log at sdmc:/switch/RommSwitch/rommswitch.log: one line per milestone
// (stream connect, decoder choice, first frame, failures), flushed at once so it survives a
// crash. Kept under ~256 KB by starting over at launch when it grew past that.
namespace Log {

void open();
void line(const char* fmt, ...) __attribute__((format(printf, 1, 2)));

}  // namespace Log
