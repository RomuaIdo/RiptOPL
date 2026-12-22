#ifndef EMBERPAD_H
#define EMBERPAD_H

// Polls (one a frame) a port reads as empty when it passes between the wired pad and a USB pad.
#define EMBERPAD_BLANK_POLLS 20

// How long the start waits for a USB pad, and how long when the 8BitDo receiver is there without its pad yet.
#define EMBERPAD_WAIT_MS      1500
#define EMBERPAD_WAIT_IDLE_MS 4500

#endif
