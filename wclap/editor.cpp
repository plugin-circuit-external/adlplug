/*
    ADLplug's and OPNplug's editor as ui.wasm: the original's editor, with a processor that passes everything on to the module
    (editor_processor.h).
*/

#include <cstdlib>
#include <emscripten.h>

#include "editor_processor.h"
#include "plugin_editor.h"
#include "resources.h"

#include <wclap_juce/editor.h>
#include <wclap_juce/editor_bridge.h>
#include <wclap_juce/file_sync.h>

RESOURCE (Res, Sans_Regular)

EM_JS (void, wclap_js_send, (const void* data, int size), {
    const host = Module["webclapHost"];
    if (host && host.send) host.send (HEAPU8.slice (data, data + size));
});

namespace
{
using ProcessorBridge = juce::webclap::ProcessorBridge;

struct App
{
    App()
    {
        connection.processor->setPlayConfigDetails (0, 2, 48000.0, 512);
        bridge.sendStateChange = [] { return true; }; // the messages carry it
        bridge.onPluginFrame = [this] (uint8_t type, const uint8_t* payload, size_t size) { receiveFrame (type, payload, size); };
    }

    void showEditor()
    {
        bridge.sendHello(); // before the editor asks the module for its banks
        editor.reset (dynamic_cast<AdlplugAudioProcessorEditor*> (connection.processor->createEditorIfNeeded()));
        if (editor == nullptr)
            return;
        files.setShipped(); // the settings that the editor has just written are the default ones
        lastWidth = editor->getWidth();
        lastHeight = editor->getHeight();
        editor->addToDesktop (0);
        editor->setVisible (true);
        editor->grabKeyboardFocus();
        bridge.sendResize (lastWidth, lastHeight);
    }

    void receive (const uint8_t* data, size_t size)
    {
        const juce::ScopedValueSetter<bool> applying (connection.applying, true);
        bridge.receive (data, size);
    }

    void tick (double timeMs)
    {
        connection.tick (juce::Time::getMillisecondCounter());
        bridge.flush();

        if (hasUserFiles && timeMs - lastFiles > 100.0)
        {
            lastFiles = timeMs;
            files.sendChanges ([this] (const std::vector<uint8_t>& frame) { bridge.sendPluginFrame (adlplug_sync::kFile, frame.data(), frame.size()); }, 4 << 20);
        }
    }

    Editor_Connection connection { [this] (uint8_t type, const void* payload, size_t size) { bridge.sendPluginFrame (type, payload, size); } };
    ProcessorBridge bridge { *connection.processor, [] (const void* data, size_t size) { wclap_js_send (data, (int) size); } };
    juce::AudioProcessor* const processor = connection.processor.get();
    std::unique_ptr<AdlplugAudioProcessorEditor> editor;
    int lastWidth = 0, lastHeight = 0;

private:
    void receiveFrame (uint8_t type, const uint8_t* payload, size_t size)
    {
        if (type == adlplug_sync::kFile)
        {
            files.receive (payload, size);
        }
        else if (type == adlplug_sync::kFilesDone)
        {
            if (! std::exchange (hasUserFiles, true) && editor != nullptr)
                editor->reload_configuration();
        }
        else
        {
            connection.receive (type, payload, size);
        }
    }

    wclap_juce::FileSync files { juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile (JucePlugin_Manufacturer) };
    double lastFiles = 0.0;
    bool hasUserFiles = false;
};

std::unique_ptr<juce::ScopedJuceInitialiser_GUI> juceInitialiser;
App* app = nullptr;
} // namespace

extern "C"
{
EMSCRIPTEN_KEEPALIVE void wclap_ui_set_screen (int width, int height)
{
    juce::webclap::setScreenSize (width, height);
}

EMSCRIPTEN_KEEPALIVE int wclap_ui_init (double pixelRatio)
{
    if (app != nullptr)
        return 1;

    juce::MemoryInputStream packed (Res::Sans_Regular.data, Res::Sans_Regular.size, false);
    juce::GZIPDecompressorInputStream unpacked (&packed, false, juce::GZIPDecompressorInputStream::gzipFormat);
    static juce::MemoryBlock font;
    unpacked.readIntoMemoryBlock (font);
    juce::webclap::registerFont (font.getData(), font.getSize(), true);
    juce::webclap::setDesktop (800, 600, pixelRatio);
    juceInitialiser = std::make_unique<juce::ScopedJuceInitialiser_GUI>();

    app = new App;
    app->showEditor();
    if (app->editor == nullptr)
        return 0;

    juce::webclap::setDesktop (app->lastWidth, app->lastHeight, pixelRatio);
    return 1;
}

/** Returns the number of dirty rectangles to copy to the canvas. */
EMSCRIPTEN_KEEPALIVE int wclap_ui_frame (double timeMs)
{
    if (app == nullptr)
        return 0;

    const auto changed = juce::webclap::tick (timeMs);
    app->tick (timeMs);

    if (app->editor->getWidth() != app->lastWidth || app->editor->getHeight() != app->lastHeight)
    {
        app->lastWidth = app->editor->getWidth();
        app->lastHeight = app->editor->getHeight();
        app->bridge.sendResize (app->lastWidth, app->lastHeight);
    }

    return changed ? (int) juce::webclap::getDirtyRects().size() : 0;
}

EMSCRIPTEN_KEEPALIVE void wclap_ui_set_desktop (int width, int height, double pixelRatio)
{
    juce::webclap::setDesktop (width, height, pixelRatio);
}

EMSCRIPTEN_KEEPALIVE const uint8_t* wclap_ui_framebuffer() { return juce::webclap::getFramebuffer(); }
EMSCRIPTEN_KEEPALIVE int wclap_ui_framebuffer_width()      { return juce::webclap::getFramebufferWidth(); }
EMSCRIPTEN_KEEPALIVE int wclap_ui_framebuffer_height()     { return juce::webclap::getFramebufferHeight(); }

/** x, y, width, height per rectangle, physical pixels. */
EMSCRIPTEN_KEEPALIVE const int* wclap_ui_dirty_rects()
{
    return reinterpret_cast<const int*> (juce::webclap::getDirtyRects().data());
}

EMSCRIPTEN_KEEPALIVE void wclap_ui_mouse (int type, float x, float y, int buttons, int modifiers)
{
    juce::webclap::mouse ((juce::webclap::MouseEventType) type, x, y, buttons, modifiers);
}

EMSCRIPTEN_KEEPALIVE int wclap_ui_wheel (float x, float y, float deltaX, float deltaY, int isSmooth, int modifiers)
{
    return juce::webclap::wheel (x, y, deltaX, deltaY, isSmooth != 0, modifiers) ? 1 : 0;
}

EMSCRIPTEN_KEEPALIVE int wclap_ui_key (int isDown, int keyCode, int textCharacter, int modifiers)
{
    return juce::webclap::key (isDown != 0, keyCode, (juce::juce_wchar) textCharacter, modifiers) ? 1 : 0;
}

EMSCRIPTEN_KEEPALIVE void wclap_ui_focus (int hasFocus) { juce::webclap::focus (hasFocus != 0); }

EMSCRIPTEN_KEEPALIVE void wclap_ui_clipboard (const char* utf8)
{
    juce::webclap::setClipboardText (juce::String::fromUTF8 (utf8));
}

/** A protocol frame from the DSP side (relayed by the host). */
EMSCRIPTEN_KEEPALIVE void wclap_ui_receive (const uint8_t* data, int size)
{
    if (app != nullptr)
        app->receive (data, (size_t) size);
}

/** Parameter list as JSON, for test hosts that have no DSP module to ask. Not part of the protocol. */
EMSCRIPTEN_KEEPALIVE const char* wclap_ui_describe()
{
    static std::string json;

    if (app == nullptr)
        return "[]";

    juce::Array<juce::var> list;

    for (auto* parameter : app->processor->getParameters())
    {
        auto* object = new juce::DynamicObject();
        object->setProperty ("id", (juce::int64) juce::webclap::ProcessorBridge::clapIdFor (*parameter));
        object->setProperty ("name", parameter->getName (64));
        object->setProperty ("value", parameter->getValue());
        object->setProperty ("text", parameter->getCurrentValueAsText());
        list.add (juce::var (object));
    }

    json = juce::JSON::toString (juce::var (list), true).toStdString();
    return json.c_str();
}

/** Display text for a normalised value, for the same test hosts. */
EMSCRIPTEN_KEEPALIVE const char* wclap_ui_value_text (uint32_t clapId, double value)
{
    static std::string text;

    if (app == nullptr)
        return "";

    if (auto* parameter = app->bridge.findParameter (clapId))
        text = parameter->getText ((float) value, 32).toStdString();
    else
        text.clear();

    return text.c_str();
}
}
