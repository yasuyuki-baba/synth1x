#include "SmokeHost.h"
#include "host/PresetSession.h"
#include "host/PatchComparison.h"
#include "host/ProcessorBridge.h"
#include "patch/PatchFormat.h"

#include <cmath>
#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>

smoke::State smoke::readFile(const std::filesystem::path& path)
{
    std::ifstream file(path, std::ios::binary);
    require(bool(file), "Cannot read preset file: " + path.string());
    return {std::istreambuf_iterator<char>(file), {}};
}

namespace
{
smoke::State patchState(const std::filesystem::path& file, int factor, bool fractional = false)
{
    std::ifstream input(file, std::ios::binary);
    smoke::require(input.good(), "Cannot read patch: " + file.string());
    const std::string text{std::istreambuf_iterator<char>(input), {}};
    synth1x::host::ProcessorBridge processor;
    std::string error;
    smoke::require(processor.loadPatch(text, error), "Patch load failed: " + error);
    if(fractional)
    {
        auto patch = synth1x::parseContinuousPatch(processor.savePatch());
        patch.values[19] = 63.75f;
        patch.values[64] = 2.25f;
        smoke::require(processor.loadPatch(synth1x::formatContinuousPatch(patch), error), "Fractional patch load failed");
    }
    smoke::require(processor.setOversamplingFactor(factor), "Invalid quality factor");
    synth1x::host::PresetBrowserState browser;
    browser.capture(processor);
    // This encodes the public session format, not a reference audio oracle.
    return synth1x::host::savePresetSession(processor, browser);
}

struct Signal
{
    double energy = 0.0, peak = 0.0;
    int samples = 0;
    void add(const smoke::Block& block)
    {
        for (const auto& channel : block)
            for (const float value : channel)
            {
                smoke::require(std::isfinite(value), "Non-finite output sample");
                energy += double(value) * value;
                peak = std::max(peak, std::abs(double(value)));
                ++samples;
            }
    }
    double rms() const { return std::sqrt(energy / samples); }
};

Signal render(smoke::Host& host, int blocks, smoke::Midi midi)
{
    Signal result;
    for (int i = 0; i < blocks; ++i)
    {
        smoke::Block output{};
        host.render(output, i == 0 ? midi : smoke::Midi::none);
        result.add(output);
    }
    return result;
}

void checkPresetFile(const auto& makeHost, const std::filesystem::path& patch,
                     const std::filesystem::path& preset)
{
    const auto play = [](smoke::Host& host) {
        std::vector<smoke::Block> output(224);
        for (size_t index = 0; index < output.size(); ++index)
        {
            const auto midi = index == 16 ? smoke::Midi::noteOn
                : index == 112 ? smoke::Midi::noteOff : smoke::Midi::none;
            host.render(output[index], midi);
        }
        return output;
    };
    auto host = makeHost();
    host->load(patchState(patch, 1));
    const auto expected = play(*host);
    host.reset();
    host = makeHost();
    host->loadPreset(preset);
    const auto actual = play(*host);
    Signal signal;
    for (size_t block = 0; block < expected.size(); ++block)
    {
        signal.add(expected[block]);
        for (size_t channel = 0; channel < expected[block].size(); ++channel)
            smoke::require(std::memcmp(expected[block][channel].data(), actual[block][channel].data(),
                smoke::frames * sizeof(float)) == 0, "Preset file changed rendered audio");
    }
    smoke::require(signal.rms() > 1e-4, "Preset comparison reference was silent");
    std::cout << "PASS: preset file renders bit-exact stereo audio\n";
}

void check(const std::string& label, const Signal& signal, bool audible, double silenceLimit = 1e-8)
{
    std::cout << label << " rms=" << signal.rms() << " peak=" << signal.peak << std::endl;
    // Authored patch contract: zero Amp Level is silent; the open sustained
    // tone must be audible. No waveform fitting, alignment or golden recordings.
    smoke::require(audible ? signal.rms() > 1e-4 : signal.peak <= silenceLimit,
        label + (audible ? ": expected sound" : ": expected silence"));
}

#ifdef SYNTH1X_SMOKE_VST3
void checkVst3Echo(const std::filesystem::path& binary, const smoke::State& state)
{
    auto baseline = smoke::makeVst3(binary);
    auto echoed = smoke::makeVst3(binary, true);
    baseline->load(state); echoed->load(state);
    double error = 0, energy = 0;
    bool identical = true;
    for(int block = 0; block < 256; ++block)
    {
        smoke::Block a{}, b{};
        const auto midi = block == 0 ? smoke::Midi::noteOn : block == 192 ? smoke::Midi::noteOff : smoke::Midi::none;
        baseline->render(a, midi); echoed->render(b, midi);
        identical = identical && std::memcmp(a.data(), b.data(), sizeof(a)) == 0;
        for(int channel = 0; channel < 2; ++channel)for(int i = 0; i < smoke::frames; ++i)
        {
            smoke::require(std::isfinite(a[channel][i]) && std::isfinite(b[channel][i]), "Non-finite echo output");
            const double difference = double(a[channel][i]) - b[channel][i];
            error += difference * difference;
            energy += double(a[channel][i]) * a[channel][i];
        }
    }
    smoke::require(energy > 1e-8, "Echo baseline was silent");
    std::cout << "VST3 host parameter echo raw stereo NRMSE=" << std::sqrt(error / energy) << std::endl;
    smoke::require(identical, "VST3 host parameter echo changed patch audio");
}
#endif
}

int main(int argc, char** argv)
{
    try
    {
        smoke::require(argc == 4 || argc == 5,
            "Usage: Synth1XAudioSmoke <vst3|clap|au> <binary> <patch-directory or source patch> [preset-file]");
        const std::string format = argv[1];
        const auto makeHost = [&]() -> std::unique_ptr<smoke::Host> {
#ifdef SYNTH1X_SMOKE_VST3
            if (format == "vst3") return smoke::makeVst3(argv[2]);
#endif
#ifdef SYNTH1X_SMOKE_CLAP
            if (format == "clap") return smoke::makeClap(argv[2]);
#endif
#ifdef SYNTH1X_SMOKE_AU
            if (format == "au") return smoke::makeAu(argv[2]);
#endif
            throw std::runtime_error("Unknown format: " + format);
        };
        if (argc == 5)
        {
            checkPresetFile(makeHost, argv[3], argv[4]);
            return 0;
        }
        auto host = makeHost();
        for (const int factor : {1, 8})
        {
#ifdef SYNTH1X_SMOKE_VST3
            if(format == "vst3")for(const bool fractional : {false, true})
                checkVst3Echo(argv[2], patchState(std::filesystem::path(argv[3]) / "legacy.sy1", factor, fractional));
#endif
            // Reuse the same instance: a successful cold-start alone would not
            // catch a later state load leaving the preceding patch sounding.
            for (const int patch : {0, 1, 0})
            {
                const bool audible = patch == 0;
                const auto name = audible ? "0-tone.sy1" : "1-mute.sy1";
                const auto label = format + " " + std::to_string(factor) + "x " + name;
                host->load(patchState(std::filesystem::path(argv[3]) / name, factor));
                // The native EQ silence graph deliberately emits a sub-1e-6
                // fill on an unmuted idle path (also covered by PlaybackBehavior).
                // Zero Amp Level must still suppress it entirely.
                const double silenceLimit = audible ? 1e-6 : 1e-8;
                check(label + " before MIDI", render(*host, 16, smoke::Midi::none), false, silenceLimit);
                check(label + " held note", render(*host, 96, smoke::Midi::noteOn), audible);
                render(*host, 96, smoke::Midi::noteOff); // Allow the zero-release envelope/FIR to drain.
                check(label + " released", render(*host, 16, smoke::Midi::none), false, silenceLimit);
            }
        }
        // Exercise the persisted A/B envelope through every actual format.
        synth1x::host::ProcessorBridge processor;
        synth1x::host::PresetBrowserState browser;
        const auto tone=patchState(std::filesystem::path(argv[3])/"0-tone.sy1",8);
        const auto mute=patchState(std::filesystem::path(argv[3])/"1-mute.sy1",8);
        smoke::require(synth1x::host::restorePresetSession(tone.data(),tone.size(),processor,browser)>0,"A/B tone fixture failed");
        synth1x::host::PatchComparison comparison;comparison.reset(processor,browser);
        smoke::require(comparison.select(1,processor,browser),"Select fixture B failed");
        smoke::require(synth1x::host::restorePresetSession(mute.data(),mute.size(),processor,browser)>0,"A/B mute fixture failed");
        for(const int slot:{0,1,0}) {
            smoke::require(comparison.select(slot,processor,browser),"Switch fixture A/B failed");
            host->load(synth1x::host::savePresetSession(processor,browser,&comparison));
            check(format+" A/B slot "+std::to_string(slot),render(*host,96,smoke::Midi::noteOn),slot==0);
            render(*host,96,smoke::Midi::noteOff);
        }
        std::cout << "PASS: " << format << " patch/state/MIDI/audio smoke" << std::endl;
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << "FAIL: " << error.what() << std::endl;
        return 1;
    }
}
