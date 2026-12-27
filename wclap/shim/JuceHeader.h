// Stands in for the JuceHeader.h that the original's build generates: the kit's JUCE modules and the name.
#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_core/juce_core.h>
#include <juce_data_structures/juce_data_structures.h>
#include <juce_events/juce_events.h>
#include <juce_graphics/juce_graphics.h>
#include <juce_gui_basics/juce_gui_basics.h>

using namespace juce;

namespace ProjectInfo
{
const char* const projectName = JucePlugin_Name;
const char* const companyName = JucePlugin_Manufacturer;
const char* const versionString = JucePlugin_VersionString;
} // namespace ProjectInfo
