//          Copyright Jean Pierre Cimalando 2018.
// Distributed under the Boost Software License, Version 1.0.
//    (See accompanying file LICENSE or copy at
//          http://www.boost.org/LICENSE_1_0.txt)

#include "worker.h"
#include "plugin_processor.h"
#include "parameter_block.h"
#include "adl/measurer.h"
#include <algorithm>
#include <cassert>

#if 1
#   define trace(fmt, ...)
#else
#   define trace(fmt, ...) fprintf(stderr, "[Worker] " fmt "\n", ##__VA_ARGS__)
#endif

Worker::Worker(AdlplugAudioProcessor &proc)
    : proc_(proc)
{
}

Worker::~Worker()
{
}

bool Worker::has_work() const
{
    return measuring_.load() || proc_.message_queue_to_worker().get_num_ready() > 0;
}

void Worker::handle_messages()
{
    Simple_Fifo &mq_recv = proc_.message_queue_to_worker();
    while (Buffered_Message msg = Messages::read(mq_recv)) {
        handle_message(msg);
        Messages::finish_read(mq_recv, msg);
    }
}

void Worker::run()
{
    handle_messages();

    if (!measurement_) {
        auto it = measure_requests_.begin();
        if (it == measure_requests_.end())
            return;
        measured_id_ = it->first;
        measured_instrument_ = it->second;
        measure_requests_.erase(it);
        measurement_.reset(new Measurer::Measurement(measured_instrument_));
    }

    // 1/150 of a second each, the host's main thread is not to wait long
    if (!measurement_->advance(20))
        return;

    Simple_Fifo &mq_send = proc_.message_queue_for_worker();
    Message_Header hdr(Worker_Message::MeasurementResult, sizeof(Messages::Worker::MeasurementResult));
    Buffered_Message msg = Messages::write(mq_send, hdr);
    if (!msg)
        return;  // full, again with the next call

    const Measurer::DurationInfo &result = measurement_->result();
    auto &body = *(Messages::Worker::MeasurementResult *)msg.data;
    body.bank = Bank_Id::from_integer(measured_id_ >> 7);
    body.program = measured_id_ & 127;
    body.instrument = measured_instrument_;
    body.ms_sound_kon = result.ms_sound_kon;
    body.ms_sound_koff = result.ms_sound_koff;
    Messages::finish_write(mq_send, msg);

    measurement_.reset();
    measuring_.store(!measure_requests_.empty());
}

void Worker::handle_message(const Buffered_Message &msg)
{
    AdlplugAudioProcessor &proc = proc_;

    Fx_Message tag = (Fx_Message)msg.header->tag;
    switch (tag) {
    case Fx_Message::RequestMeasurement: {
        const auto &body = *(const Messages::Fx::RequestMeasurement *)msg.data;
        Bank_Id id = body.bank;
        unsigned program = body.program;
        trace("Measurement requested for %c%u:%u:%u",
              id.percussive ? 'P' : 'M', id.msb, id.lsb, program);
        uint32_t full_id = (id.to_integer() << 7) | program;
        measure_requests_[full_id] = body.instrument;
        if (measurement_ && measured_id_ == full_id)
            measurement_.reset();  // of an instrument which has changed since
        measuring_.store(true);
        break;
    }
    case Fx_Message::RequestChipSettings: {
        const auto &body = *(const Messages::Fx::RequestChipSettings *)msg.data;
        unsigned emulator = body.cs.emulator;
        unsigned nchip = std::min(std::max(body.cs.chip_count, 1u), 100u);
        trace("Chip settings requested");
        const ScopedLock lock(proc.player_lock());
        proc.panic_nonrt();
        proc.set_chip_emulator_nonrt(emulator);
        proc.set_num_chips_nonrt(nchip);
#if defined(ADLPLUG_OPL3)
        unsigned n4op = std::min(body.cs.fourop_count, 6 * nchip);
        proc.set_num_4ops_nonrt(n4op);
#elif defined(ADLPLUG_OPN2)
        proc.set_chip_type_nonrt(body.cs.chip_type);
#endif
        proc.mark_for_notification(Cb_ChipSettings);
        break;
    }
    default:
        assert(false);
    }
}
