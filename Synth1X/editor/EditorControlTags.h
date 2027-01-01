#pragma once
#include <cstddef>

namespace synth1x::editor::native
{
inline constexpr int headerTag=1050,previousPatchTag=1051,nextPatchTag=1052,addTag=1053,aboutTag=1054,saveTag=1055;
inline constexpr int aboutPanelTag=1056;
inline constexpr int paletteTag=1043;
inline constexpr int oversamplingTag=1013;
inline constexpr int displayScaleTag=1014;
inline constexpr int delayTimingTag=1030;
inline constexpr int bankTag = 1000, presetTag = 1001, statusTag = 1002, parameterTag = 2000;
inline constexpr int comparisonTag=1040,copyATag=1041,copyBTag=1042;
inline constexpr int synthTabsTag=2999;
inline constexpr int panelTag = 3000;
inline constexpr int previewTag=3040;
inline constexpr int midiPanelTag=3020;
inline constexpr int midiProgramsTag=3024;
inline constexpr int keyboardTag=1010, keyboardToggleTag=1011;
inline constexpr int libraryListTag=4000, librarySearchTag=4001, bankFilterTag=4002, tagFilterTag=4003;
inline constexpr int libraryFiltersTag=4010;
inline constexpr int libraryMatchesTag=4017, previousBankTag=4018, nextBankTag=4019;
inline constexpr int libraryActivityTag=4020;
inline constexpr int favoritesTag=4004, tagsEditTag=4005, selectedNameTag=4006;
inline constexpr int libraryFirstTag=4000, libraryLastTag=4020, tabsTag=1004;
inline constexpr int refreshTag=4008,clearFiltersTag=4009,autoTagsTag=4016;
inline constexpr int soundHeadingTag=4011,bankHeadingTag=4012,tagsHeadingTag=4013;
}
