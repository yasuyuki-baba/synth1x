#pragma once
#include <functional>
#include <string>
#include <vector>

#ifdef __OBJC__
@class UIViewController;
#endif

namespace synth1x::editor::native
{
// Hand the selection to the library job. It reads from Files off the main
// thread and owns the staged copies until registration finishes.
using ReadMobileDocuments = std::function<std::vector<std::string>()>;
void pickMobileDocuments(void* view, bool folder, std::function<void(ReadMobileDocuments)> selected);
void confirmMobileReplace(void* view, const std::string& message, std::function<void()> replace);
void promptMobileRename(void* view, const std::string& currentName, std::function<void(const char*)> submit);
void exportMobileDocument(void* view, std::string filename, std::string contents,
                          std::function<void(std::string error)> completion);

#ifdef __OBJC__
void presentMobileDialog(void* view, UIViewController* dialog);
#endif
}
