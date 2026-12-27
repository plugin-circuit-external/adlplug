//          Copyright Jean Pierre Cimalando 2018.
// Distributed under the Boost Software License, Version 1.0.
//    (See accompanying file LICENSE or copy at
//          http://www.boost.org/LICENSE_1_0.txt)

#include "emulator_icon.h"

Image create_emulator_icon(const String &emulator_name)
{
    if (emulator_name.isEmpty())
        return Image();

    // the shape of the button, large enough for a sharp picture on every screen
    const int width = 304;
    const int height = 80;
    Image image(Image::ARGB, width, height, true);
    Graphics g(image);

    const String name = emulator_name.upToFirstOccurrenceOf(" ", false, false);
    const Rectangle<float> bounds(2.0f, 2.0f, width - 4.0f, height - 4.0f);
    // the names start with different letters, so do the colours
    const float hue = (float)((name.hashCode() & 0xff) / 256.0);
    g.setColour(Colour::fromHSV(hue, 0.35f, 0.35f, 1.0f));
    g.fillRoundedRectangle(bounds, 16.0f);
    g.setColour(Colours::white);
    g.setFont(Font(FontOptions(Font::getDefaultSansSerifFontName(), 50.0f, Font::bold)));
    g.drawText(name, bounds, Justification::centred, false);
    return image;
}
