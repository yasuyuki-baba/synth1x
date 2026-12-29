// Convert the hosted AU view's screen bounds to AXe taps in UIKit points.
#include "editor/EditorLibraryColumns.h"
#include "editor/EditorTypography.h"
#include "editor/MobileEditorLayout.h"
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
    const double left = x + (width - int(layout.width * layout.scale)) / 2;
    const double top = y + (height - int(layout.height * layout.scale)) / 2;
    const auto tap = [&](const char* key, double px, double py) {
        std::printf("\"%s\":[%.2f,%.2f]", key, left + px * layout.scale, top + py * layout.scale);
    };
    const auto menu = [&](EditorBounds button, const char* key, const char* item, int row) {
        const double center = button.x + button.width / 2.;
        tap(key, center, button.y + button.height / 2.);
        std::putchar(',');
        // The pinned IPopupMenuControl opens below its anchor with no callout.
        constexpr double pad = 5, gap = 2, cell = EditorTypography::input;
        tap(item, center, button.y + button.height + pad + cell / 2 + row * (cell + gap));
    };
    std::putchar('{');
    menu(header.add, "add", "files", 0);
    std::putchar(',');
    tap("load", library.list.x + columns.nameLeft + 32, library.list.y + library.list.height / (2. * library.rows));
    std::putchar(',');
    menu(header.save, "save", "export", 2);
    std::puts("}");
}
