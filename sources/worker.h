//          Copyright Jean Pierre Cimalando 2018.
// Distributed under the Boost Software License, Version 1.0.
//    (See accompanying file LICENSE or copy at
//          http://www.boost.org/LICENSE_1_0.txt)

#pragma once
#include "JuceHeader.h"
#include "messages.h"
#include "adl/instrument.h"
#include <atomic>
#include <memory>
#include <unordered_map>
class AdlplugAudioProcessor;
struct Buffered_Message;
namespace Measurer { class Measurement; }

// Does the work which takes too long for the audio thread. It has no thread of
// its own: the main thread calls it regularly, and measurements advance a bit
// with every call.
class Worker {
public:
    explicit Worker(AdlplugAudioProcessor &proc);
    ~Worker();

    // Main thread: takes the requests of the audio thread
    void handle_messages();
    // Main thread: takes the requests, and advances the measurements
    void run();
    // Any thread: whether there is something to do
    bool has_work() const;

private:
    AdlplugAudioProcessor &proc_;
    std::unordered_map<uint32_t, Instrument> measure_requests_;
    std::unique_ptr<Measurer::Measurement> measurement_;
    uint32_t measured_id_ = 0;
    Instrument measured_instrument_;
    std::atomic<bool> measuring_ {false};

    void handle_message(const Buffered_Message &msg);
};
