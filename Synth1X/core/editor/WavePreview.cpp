#include "WavePreview.h"
#include "../dsp/FrequencyModulation.h"
#include "../dsp/OscillatorPhase.h"
#include "../dsp/OscillatorSection.h"
#include "../dsp/VoiceTuning.h"
#include "../patch/Synth1Tuning.h"

namespace synth1x::editor
{
OscillatorPreview::OscillatorPreview(const Values& values)
{
    const auto [first,second,sub,width,mix,fm,sync,ring,stack,subLevel,subDown,
                pitch,fine,track,shift,masterFine,start]=values;
    constexpr float rate=48000.f;
    static const WaveTableBank bank=[] {
        WaveTableBank tables;
        tables.loadNative(rate);
        return tables;
    }();

    const dsp::VoiceTuning tuning({
        .secondTracksKeyboard=track!=0,.keyShift=shift,.fine=fineTuneCents(masterFine),
        .secondPitch=float(coarseTuneSemitones(int(std::lround(pitch)))),.secondFine=fineTuneCents(fine)
    },60);
    const auto hz=tuning.prepareCore(0);

    // The source selectors have different orders and defaults. The section
    // expects saw, pulse, triangle, sine, noise in that order.
    dsp::OscillatorSection oscillator;
    oscillator.prepare({rate,steps+1,1});
    oscillator.params.osc1Wave=first>=1 && first<=3 ? int(first)-1 : 3;
    oscillator.params.osc2Wave=second==4 ? 4 : second>=1 && second<=3 ? int(second)-1 : 0;
    oscillator.stackDial=stack;
    constexpr int subShapes[]{3,2,0,1};

    // Start a fresh note locally. Even random phase and noise must redraw
    // identically without consuming the running instrument's random state.
    dsp::OscillatorPhaseRandom random;
    dsp::OscillatorPhaseState phase;
    phase.setDial(start);
    phase.start(random);
    oscillator.osc1.setPhaseFixed27(phase.osc1);
    oscillator.osc2.setPhaseFixed27(phase.osc2);
    oscillator.stackPhases=phase.lanes;
    oscillator.subSharedPhase=phase.osc1;

    const float depth=float(dsp::FrequencyModulation::depth(double(fm),0.));
    const dsp::OscillatorSection::Input input{
        .firstFrequency=hz.first,.secondFrequency=hz.second,
        .pulseWidth=width/127.f,.mix=mix/127.f,.fmDepth=depth,
        .sync=sync!=0,.ring=ring!=0,.subGain=subLevel*4.f/127.f,
        .subShape=sub>=0 && sub<=3 ? subShapes[int(sub)] : 3,.subOctave=subDown==1 ? -1 : 0,
        .bank=&bank,.correctFmPhase=true,.fmTargetActive=depth!=0
    };
    balance=input.mix;
    fmActive=depth!=0 && !input.ring;
    syncActive=input.sync;
    ringActive=input.ring;
    // An oscillator can still drive the other one at either end of Mix.
    sourceActive={balance<1 || syncActive || ringActive,
                  balance>0 || fmActive,
                  balance<1 && input.subGain>0};

    // Compare with the same note, including its initial phases and noise seed.
    // Keep the mix and Sub gain fixed so only the oscillator links change.
    const bool linked=fmActive || syncActive || ringActive;
    auto uncoupled=oscillator;
    auto plain=input;
    plain.fmDepth=0;
    plain.fmTargetActive=plain.sync=plain.ring=false;

    for(int i=0;i<=steps;++i)
    {
        // The reset affects the next sample. The Sync reference can wrap
        // separately from the audible phase when FM carries a fraction.
        const auto before=oscillator.getSyncPhase();
        samples[i]=oscillator.processSample(input);
        peak=std::max(peak,std::abs(samples[i]));
        if(syncActive && i<steps) resets[i+1]=oscillator.getSyncPhase()<before;
        if(linked)
        {
            direct[i]=uncoupled.processSample(plain);
            directPeak=std::max(directPeak,std::abs(direct[i]));
            showDirect|=direct[i]!=samples[i];
        }
    }
}
}
