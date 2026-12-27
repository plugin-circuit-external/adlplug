#pragma once

#include "plugin_processor.h"
#include "sync.h"

#include <functional>
#include <list>
#include <memory>
#include <vector>

/** The editor's processor in ui.wasm, and what it exchanges with the one in the module. */
struct Editor_Connection
{
    using Sender = std::function<void (uint8_t type, const void* payload, size_t size)>;

    explicit Editor_Connection (Sender);
    ~Editor_Connection();

    void receive (uint8_t type, const uint8_t* payload, size_t size);

    /** Once per frame. */
    void tick (uint32_t milliseconds);

    void post (User_Message tag, const void* body, unsigned size);
    void partChanged (unsigned part);

    std::unique_ptr<AdlplugAudioProcessor> processor;
    bool applying = false; // what changes comes from the module

private:
    void receivePart (const uint8_t* payload, size_t size);

    Sender send;
    std::list<std::vector<uint8_t>> incoming;
    adlplug_sync::PartFrame known[16]; // what the module has, with the number of the last change here
    bool changed[16] {};
    uint32_t lastEdit = 0, lastMessage = 0, lastPoll = 0; // milliseconds
};
