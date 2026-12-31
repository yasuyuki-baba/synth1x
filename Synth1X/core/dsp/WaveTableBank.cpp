#include "WaveTableBank.h"
#include "StackTableData.h"
#include <utility>

namespace synth1x
{
    void WaveTableBank::loadNative(float sampleRate)
    {
        namespace tables = dsp::StackTableData;
        static_assert(WaveTableBank::fineBits == tables::extraPhaseBits);

        const float nyquist = sampleRate * 0.5f;
        setAliasBorderHz(nyquist);

        ShapeTables banded;
        for (const auto border : dsp::oscillatorBorders)
            banded.infos.push_back({banded.infos.size() * tables::nativeLength,tables::nativeLength,border});

        banded.sharedSampleCount = tables::nativeBandSamples;
        banded.fineSamples = tables::saw;
        banded.sharedSamples = tables::nativeSaw;
        setShapeTables(0,banded);
        setShapeTables(5,banded);

        banded.fineSamples = tables::square;
        banded.sharedSamples = tables::nativeSquare;
        setShapeTables(1,banded);

        banded.fineSamples = tables::triangle;
        banded.sharedSamples = tables::nativeTriangle;
        setShapeTables(2,std::move(banded));

        ShapeTables sine;
        sine.infos.push_back({0,tables::nativeLength,nyquist});
        sine.fineSamples = tables::sine;
        sine.sharedSamples = tables::nativeSine;
        sine.sharedSampleCount = tables::nativeLength;
        setShapeTables(3,std::move(sine));
    }
}
