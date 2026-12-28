#pragma once
#include <algorithm>

namespace synth1x::editor
{
// Offsets from the result list's left edge, shared by headings, rows and hit tests.
struct EditorLibraryColumns
{
    int nameLeft,nameRight,bankLeft,bankRight,tagsLeft;
};

inline constexpr EditorLibraryColumns editorLibraryColumns(int width)
{
    // Keep the favorite and color markers and both gutters fixed. Sound and
    // Bank take a quarter each of the change from desktop width, Tags the rest.
    const int delta=(std::max(width,680)-1240)/4;
    return {50,355+delta,370+delta,700+2*delta,720+2*delta};
}
}
