// Build-host tool. Share the product's harmonic counts, accumulation and gains.
#include "OscillatorTables.h"
#include "StackTableData.h"
#include <cstdio>
#include <numbers>

int main(int argc, char** argv)
{
    if (argc != 2) return 1;
    using namespace synth1x::dsp;
    std::vector<float> sine(StackTableData::length);
    constexpr auto density = StackTableData::length / oscillatorSine.size();
    for (size_t i = 0; i < sine.size(); ++i)
        sine[i] = i % density == 0 ? oscillatorSine[i / density]
            : static_cast<float>(std::sin(2.0 * std::numbers::pi * i / sine.size()));

    const auto saw = buildNativeSaw(sine);
    const auto triangle = buildNativeTriangle(sine);
    std::vector<float> square(saw.data.size());
    for (const auto& band : saw.infos)
        for (size_t i = 0; i < band.length; ++i)
            square[band.offset+i] = .5f * (saw.data[band.offset+i]
                - saw.data[band.offset+((i+band.length/2)&(band.length-1))]);

    auto* output = std::fopen(argv[1], "w");
    if (!output) return 1;
    std::fputs("#include \"StackTableData.h\"\nnamespace synth1x::dsp::StackTableData {\n", output);
    const auto emit = [&](const char* name, const std::vector<float>& samples, size_t stride = 1) {
        std::fprintf(output, "const float %s[] = {\n", name);
        for (size_t i = 0; i < samples.size() / stride; ++i)
            std::fprintf(output, "%af,%c", static_cast<double>(samples[i * stride]), i%8==7 ? '\n' : ' ');
        std::fputs("};\n", output);
    };
    emit("saw", saw.data);
    emit("square", square);
    emit("triangle", triangle.data);
    emit("sine", sine);
    emit("nativeSaw", saw.data, density);
    emit("nativeSquare", square, density);
    emit("nativeTriangle", triangle.data, density);
    emit("nativeSine", sine, density);
    std::fputs("}\n", output);
    const bool failed = std::ferror(output);
    return std::fclose(output) != 0 || failed;
}
