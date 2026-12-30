// sysperf.h: what the PC's processor and the game's graphics card are doing, as Windows tells it, read as FiveM reads it
// for cl_drawPerf: the performance counters (PDH) for use, the display driver (D3DKMT) for the temperature.
//
// A thread of its own reads them twice a second, as listing the card's counters can take longer than a frame. It runs
// only while something asks (latest) and ends by itself some seconds after.
#pragma once

namespace sysperf {

// Negative: not known on this PC.
struct Reading {
    float cpu = -1;        // percent, all the processor
    float gpu = -1;        // percent, the busiest engine of the card the game draws on (as the Task Manager)
    float gpuTemp = -1;    // degrees C
    float vramGame = -1;   // GB this game holds
    float vramUsed = -1;   // GB in use by all programs
    float vramTotal = -1;  // GB
};

// The newest reading; starts the thread when it is not running.
Reading latest();
// vimp.dll is being unloaded while the game goes on (DllMain): waits for the thread's end, a second at most.
void stop();

}  // namespace sysperf
