// SPDX-License-Identifier: MIT
#pragma once

#include <memory>

class AudioChannel;

// Connects to PipeWire as an ordinary client, in a thread of its own
// (pw_thread_loop), binds the profiler that module-profiler offers (on
// by default; pw-top reads it too) and every node, and posts the
// profiler's cycles and the nodes' names to the channel. Only built
// with libpipewire (-Dpipewire).
class PipeWireSource
{
public:
    explicit PipeWireSource(AudioChannel &channel);
    ~PipeWireSource();
    PipeWireSource(const PipeWireSource &) = delete;
    PipeWireSource &operator=(const PipeWireSource &) = delete;

    // Starts the thread; false (and the channel told why) if PipeWire
    // cannot be reached. It does not reconnect.
    bool start();

    struct Impl;

private:
    std::unique_ptr<Impl> d;
};
