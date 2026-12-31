// Convert the hosted AU view's screen bounds to AXe taps in UIKit points.
#include "editor/EditorLibraryColumns.h"
#include "editor/EditorTypography.h"
#include "editor/MobileSynthLayout.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>

int main(int argc, char** argv)
{
    using namespace synth1x::editor;
    if (argc != 5) return 2;
    double bounds[4];
    for (int i = 0; i < 4; ++i)
    {
        char* end = nullptr;
        bounds[i] = std::strtod(argv[i+1], &end);
        if (end == argv[i+1] || *end || !std::isfinite(bounds[i]) || std::abs(bounds[i]) > 65536) return 2;
    }
    const auto [x, y, width, height] = bounds;
    if (width < 1 || height < 1) return 2;

    // Match IGraphics' truncated window dimensions and resizeMobileEditor centering.
    const auto layout = mobileEditorLayout(int(width), int(height), false);
    const auto header = mobileLibraryHeader(layout.width);
    const auto library = mobileLibraryLayout(layout);
    const auto columns = editorLibraryColumns(library.list.width);
    const auto tap = [&](const MobileEditorLayout& view, const char* key, double px, double py) {
        const double left = x + (width - int(view.width * view.scale)) / 2;
        const double top = y + (height - int(view.height * view.scale)) / 2;
        std::printf("\"%s\":[%.2f,%.2f]", key, left + px * view.scale, top + py * view.scale);
    };
    const auto menu = [&](EditorBounds button, const char* key, const char* item, int row) {
        const double center = button.x + button.width / 2.;
        tap(layout, key, center, button.y + button.height / 2.);
        std::putchar(',');
        // The pinned IPopupMenuControl opens below its anchor with no callout.
        constexpr double pad = 5, gap = 2, cell = EditorTypography::input;
        tap(layout, item, center, button.y + button.height + pad + cell / 2 + row * (cell + gap));
    };
    std::putchar('{');
    menu(header.add, "add", "files", 0);
    std::putchar(',');
    tap(layout, "load", library.list.x + columns.nameLeft + 32, library.list.y + library.list.height / (2. * library.rows));
    std::putchar(',');
    menu(header.save, "save", "export", 2);
    // Sample the active fill above the label, inside the same cell we tap.
    const auto tabs = mobileSynthTabs(layout);
    for (std::size_t i = 0; i < mobileSynthLabels.size(); ++i)
    {
        std::putchar(',');
        tap(layout, mobileSynthLabels[i], tabs.x + tabs.width * (i + 0.5) / mobileSynthLabels.size(),
            tabs.y + tabs.height * 0.2);
    }
    // Showing the keyboard can change the scale and the footer position.
    const auto open = mobileEditorLayout(int(width), int(height), true);
    std::putchar(',');
    tap(layout, "show", layout.width - 100, layout.footer + 26);
    std::putchar(',');
    tap(open, "hide", open.width - 100, open.footer + 26);
    std::putchar(',');
    tap(open, "key", open.width / 2., open.footer + 116); // C4 near the front of the white key.
    std::puts("}");
}
