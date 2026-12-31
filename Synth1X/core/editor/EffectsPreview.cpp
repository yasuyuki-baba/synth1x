#include "EffectsPreview.h"
#include "../dsp/ChorusKernel.h"
#include "../dsp/MultiEffect.h"
#include "../dsp/OutputTone.h"
#include "../dsp/PeakEq.h"
#include "../dsp/Phaser.h"
#include <complex>
#include <numbers>

namespace synth1x::editor
{
namespace
{
constexpr float sampleRate=48000.f;
constexpr double twoPi=2.*std::numbers::pi;
}

EffectWaveform::EffectWaveform(int type,float first,float second,float third)
{
    // An isolated mono instance keeps the preview independent of playback.
    // Let the distortion filters settle, but show the compressor's attack.
    dsp::MultiEffect effect;
    effect.prepare(sampleRate);
    effect.setDials(first,second,third);
    const auto mode=static_cast<MultiEffectType>(type);
    for(int i=0;i<=steps;++i) input[i]=float(.25*std::sin(3*twoPi*i/steps));
    if(isDistortion(mode))
    {
        output=input;
        effect.process(mode,output.data(),nullptr,steps,false);
    }
    output=input;
    effect.process(mode,output.data(),nullptr,steps+1,false);
    for(const auto sample:output) peak=std::max(peak,std::abs(sample));
}

PhaserPreview::PhaserPreview(int type,float depth,float rate,float feedback)
    : pairs(type==9 ? 6 : type==8 ? 4 : type==7 ? 2 : 1)
{
    dsp::Phaser phaser;
    phaser.prepare(sampleRate);
    phaser.setDials(depth,rate,feedback,pairs);
    const auto settings=phaser.snapshot();
    low=settings[0];
    high=settings[1];
    rateHz=settings[2];
    gain=settings[3];
}

double PhaserPreview::decibels(double hz,bool upper) const
{
    // Each pair cascades two identical all-pass stages. Feedback comes
    // from the previous sample, before the 50/50 mix with the dry input.
    const double f=4.*(upper ? high : low)/sampleRate;
    const double c=(1.-f)/(1.+f);
    const auto z=std::polar(1.,-twoPi*hz/sampleRate);
    const auto stage=(z-c)/(1.-c*z);
    const auto pair=stage*stage;
    auto wet=pair;
    for(int i=1;i<pairs;++i) wet*=pair;
    const auto response=.5*(1.+wet/(1.-gain*z*wet));
    return 20.*std::log10(std::max(1.e-8,std::abs(response)));
}

ChorusPreview::ChorusPreview(int type,float time,float depth,float rate,float feedback,float level)
    : voices(type==1 || type==4 ? type : 2),feedbackGain(.99f*(feedback-64)/64.f),wet(level/127.f)
{
    using Kernel=dsp::ChorusKernel;
    // Quantize the tap positions in frames before interpolating dial knots.
    const auto delay=[](int t) {return std::floor(sampleRate*Kernel::timeSeconds(t));};
    constexpr float framesPerMs=sampleRate/1000.f;
    delayMs=dsp::interpolateDial(time,delay)/framesPerMs;
    rateHz=Kernel::rateHz(rate);
    excursionMs=dsp::interpolateDial(time,[&](int t) {
        return dsp::interpolateDial(depth,[&](int d) {
            const float frames=std::floor(delay(t)*Kernel::depthRatio(d));
            return dsp::interpolateDial(rate,[&](int r) {
                // At high rates the tap can move at most one frame per sample.
                const float period=std::floor(sampleRate/Kernel::rateHz(r));
                return std::min(frames,std::floor(period/float(twoPi)));
            });
        });
    })/framesPerMs;
}

float ChorusPreview::tapMs(int tap,float cycles) const
{
    // At 1x L and R share a tap. At 2x they are a quarter cycle apart.
    // The additional two taps at 4x mirror the first pair.
    return delayMs+excursionMs*std::sin(float(twoPi)*(cycles-(voices==1 ? 0.f : .25f*tap)));
}

EqualizerPreview::EqualizerPreview(float frequency,float level,float q,float tone,float rate)
{
    // Both EQ stages use whole-Hz rates. A host can open the editor before setup.
    rate=std::isfinite(rate) && rate>=1.f ? std::floor(rate) : sampleRate;
    radiansPerHz=twoPi/rate;
    if(level!=64.f)
    {
        dsp::PeakEq filter;
        filter.prepare(rate);
        filter.setDials(frequency,level,q);
        const auto [hz,gain,quality,b0,b1,b2,a1,a2]=filter.snapshot();
        peak={b0,b1,b2,a1,a2};
    }

    dsp::OutputTone stage;
    stage.prepare(rate);
    stage.setFractionalDial(tone);
    if(stage.isBypassed()) return;
    // Recover both numerator coefficients from the first two impulse
    // samples. Between 64 and 65 the second tap changes sign continuously.
    toneFeedback=stage.getFeedback();
    toneB0=stage.process(1.f,0);
    toneB1=stage.process(0.f,0)-toneFeedback*toneB0;
}

float EqualizerPreview::decibels(float x) const
{
    const double hz=20.*std::pow(1000.,x);
    const auto z=std::polar(1.,-radiansPerHz*hz);
    const auto [b0,b1,b2,a1,a2]=peak;
    const auto peakGain=(b0+z*(b1+z*b2))/(1.+z*(a1+z*a2));
    const auto toneGain=(toneB0+z*toneB1)/(1.-z*toneFeedback);
    return float(20.*std::log10(std::max(1.e-8,std::abs(peakGain*toneGain))));
}
}
