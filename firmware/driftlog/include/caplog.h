// caplog.h - a diary of the audio input (v3.72.4): every moment that samples were lost, and during a test one line a minute
// with the totals. It tells which note was being measured, and what the module was writing just then.
// On the SD card in /capture.csv (and /capture_old.csv when that gets big), download: /capture.csv. Without a card only the
// last ones, in memory.
#pragma once
#include <functional>

namespace caplog {
void begin();
void poll();  // from the control task, after octdrift::poll(): the same task, so "which note" is right (to 0.1 s)
void read(const std::function<bool(const char *, int)> &to);  // the whole file with its head, in pieces. to = false: stop
}  // namespace caplog
