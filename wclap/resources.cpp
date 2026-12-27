// The original's embedded files, in place of sources/resources.cc: that has its banks, which have no licence (NOTES.md).

#include "resources.h"

#include "BinaryData.h"

#define ADLPLUG_RESOURCE(id, file) extern const Data id; const Data id { BinaryData::file, (std::size_t) BinaryData::file##Size };

namespace Res
{
#if defined (ADLPLUG_OPL3)
ADLPLUG_RESOURCE (opl3_banks_pak, adlplug_pak)
#else
ADLPLUG_RESOURCE (opn2_banks_pak, opnplug_pak)
#endif

#if ! defined (ADLPLUG_HEADLESS)
#if defined (ADLPLUG_OPL3)
ADLPLUG_RESOURCE (opl3_logo, adlmidi_png)
ADLPLUG_RESOURCE (opl3_tiny_logo, adl_png)
#else
ADLPLUG_RESOURCE (opn2_logo, opnmidi_png)
ADLPLUG_RESOURCE (opn2_tiny_logo, opn_png)
#endif
ADLPLUG_RESOURCE (emoji_u1f4a1, emoji_u1f4a1_png)
ADLPLUG_RESOURCE (emoji_u1f4be, emoji_u1f4be_png)
ADLPLUG_RESOURCE (emoji_u1f4c2, emoji_u1f4c2_png)
ADLPLUG_RESOURCE (emoji_u1f4dd, emoji_u1f4dd_png)
ADLPLUG_RESOURCE (emoji_u2328, emoji_u2328_png)
ADLPLUG_RESOURCE (emoji_u2795, emoji_u2795_png)
ADLPLUG_RESOURCE (knob_skin, knobskin_png)
ADLPLUG_RESOURCE (slider_skin, sliderskin_png)
ADLPLUG_RESOURCE (Mono_BoldItalic, MonoBoldItalic_ttf_gz)
ADLPLUG_RESOURCE (Mono_Bold, MonoBold_ttf_gz)
ADLPLUG_RESOURCE (Mono_Italic, MonoItalic_ttf_gz)
ADLPLUG_RESOURCE (Mono_Regular, MonoRegular_ttf_gz)
ADLPLUG_RESOURCE (Sans_BoldItalic, SansBoldItalic_ttf_gz)
ADLPLUG_RESOURCE (Sans_Bold, SansBold_ttf_gz)
ADLPLUG_RESOURCE (Sans_Italic, SansItalic_ttf_gz)
ADLPLUG_RESOURCE (Sans_Regular, SansRegular_ttf_gz)
ADLPLUG_RESOURCE (Serif_BoldItalic, SerifBoldItalic_ttf_gz)
ADLPLUG_RESOURCE (Serif_Bold, SerifBold_ttf_gz)
ADLPLUG_RESOURCE (Serif_Italic, SerifItalic_ttf_gz)
ADLPLUG_RESOURCE (Serif_Regular, SerifRegular_ttf_gz)
#endif
} // namespace Res
