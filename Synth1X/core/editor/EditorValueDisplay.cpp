#include "EditorValueDisplay.h"
#include "../dsp/LfoClock.h"
#include <numeric>

namespace synth1x::editor
{
LfoRateDisplay::LfoRateDisplay(float dial,bool synced)
{
    dial=std::clamp(dial,0.f,127.f);
    if(!synced)
    {
        const float hz=dsp::LfoClock::freeRateHz(dial);
        value=editorDecimal(hz,hz<1.f ? 3 : 2," Hz");
        cycles=1.f+dial/32.f;
        return;
    }

    // Use the same compressed range as the free clock, but keep the
    // waveform stationary while the dial stays on one musical division.
    const int ticks=dsp::LfoClock::tempoTicks(int(std::lround(dial)));
    cycles=1.f+4.f*std::log(1536.f/ticks)/std::log(1536.f);
    // A whole note spans 96 ticks. Use familiar dotted and triplet
    // labels for standard notes and exact fractions for longer periods.
    for(int denominator=1;denominator<=64;denominator*=2)
    {
        const int length=ticks*denominator;
        if(length==144 || length==64)
        {
            value="1/"+std::to_string(denominator)+(length==144 ? " D" : " T");
            return;
        }
    }
    const int factor=std::gcd(ticks,96);
    value=std::to_string(ticks/factor)+"/"+std::to_string(96/factor);
}
}
