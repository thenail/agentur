#include "pch.h"
#include "Ui/Arrangement.h"

namespace Agentur::Core::Ui
{
    Arrangement Arrangement::Of(int chats, int active, double width, double height)
    {
        Arrangement made;
        chats = std::clamp(chats, 1, Most);
        made.Places.resize(static_cast<size_t>(chats));
        bool row = chats < 4 && width >= chats * Wide;
        bool square = !row && chats > 2 && width >= 2 * Wide && height >= 2 * High;
        if (!row && !square)
        {
            made.Tabs = chats > 1;
            made.Places[static_cast<size_t>(std::clamp(active, 0, chats - 1))].Shown = true;
            return made;
        }
        made.Columns = row ? chats : 2;
        made.Rows = row ? 1 : 2;
        for (int i = 0; i < chats; ++i) made.Places[static_cast<size_t>(i)] = { true, i / made.Columns, i % made.Columns, 1 };
        // The third of three has the lower half for itself.
        if (square && chats == 3) made.Places[2].Columns = 2;
        return made;
    }
}
