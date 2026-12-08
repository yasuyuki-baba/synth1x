#include "host/PatchCatalog.h"
#include "host/PresetSession.h"

#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>

int main(int argc, char** argv)
{
    if (argc != 3 && argc != 4)
    {
        std::cerr << "Usage: Synth1XPresetPrototype PATCH.sy1 OUTPUT.s1xpreset\n"
                     "       Synth1XPresetPrototype --favorites LIBRARY OUTPUT_DIRECTORY\n";
        return 2;
    }
    try
    {
        using namespace synth1x::host;
        namespace fs = std::filesystem;
        const auto write = [](const std::string& text, const std::string& name, int program, const fs::path& output) {
            ProcessorBridge processor;
            std::string error;
            if (!processor.loadProgram(text, program, error, name))
                throw std::runtime_error(error);
            PresetBrowserState browser;
            browser.patchName = processor.currentPatchName();
            browser.capture(processor);
            const auto state = savePresetSession(processor, browser);
            std::ofstream file(output, std::ios::binary);
            if (!file.write(reinterpret_cast<const char*>(state.data()), state.size()))
                throw std::runtime_error("Could not write " + output.string());
        };
        if (argc == 3)
        {
            std::ifstream input(fs::u8path(argv[1]), std::ios::binary);
            if (!input)
                throw std::runtime_error("Could not open the source patch");
            const std::string text{std::istreambuf_iterator<char>(input), {}};
            write(text, {}, 0, fs::u8path(argv[2]));
        }
        else
        {
            if (std::string_view(argv[1]) != "--favorites")
                throw std::runtime_error("Expected --favorites");
            PatchCatalog catalog(fs::u8path(argv[2]));
            std::string error;
            if (!catalog.reload(error))
                throw std::runtime_error(error);
            const auto directory = fs::u8path(argv[3]);
            if (!fs::create_directory(directory))
                throw std::runtime_error("Choose a new output directory");
            size_t index = 0;
            for (const auto& entry : catalog.patches())
                if (entry.favorite)
                {
                    if (!entry.error.empty())
                        throw std::runtime_error(entry.patch.name + ": " + entry.error);
                    auto name = entry.patch.name;
                    for (char& ch : name)
                        if (static_cast<unsigned char>(ch) < 32 || std::string_view("\\/:*?\"<>|").find(ch) != std::string_view::npos)
                            ch = '_';
                    write(entry.patch.text, entry.patch.name, entry.program,
                          directory / fs::u8path(std::to_string(++index) + " - " + name + ".s1xpreset"));
                }
            std::cout << index << " Favorites exported\n";
        }
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
