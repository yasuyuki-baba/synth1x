#pragma once
#include "ReceiverControls.h"
#include "FractionalDial.h"
#include "FilterEnvelope.h"
#include "Portamento.h"
#include "FrequencyModulation.h"
#include "OscillatorCoarsePitch.h"
#include <cmath>
#include <limits>

namespace synth1x::dsp
{
    struct OscillatorControlSettings
    {
        bool envelopeEnabled {},oscillatorLfo {},applyPortamento {},envelopeFm {},fmLfo {};
        float portamentoDial {-1};
        float sampleRate {44100.0f};
        float fmAmount {};
        bool ringMod {};
    };
    // Caller-owned buffers and state; no global clocks, RNG or voice lifecycle.
    struct OscillatorControlRenderer
    {
        static void envelope(const OscillatorControlSettings& config,const ReceiverLfoView& lfos,
            FilterEnvelope& state,int count,VoiceControlBuffer& pitch,VoiceSpanBuffer& remaining)
        {
            if(!config.envelopeEnabled)
            {
                std::fill_n(pitch.data(),count,0);
                for(int i=0;i<count;++i)remaining[i]=count-i;
                return;
            }
            int position=0;
            while(position<count)
            {
                int frames=count-position;
                if(config.oscillatorLfo)frames=lfos.oscillatorFrames(position,frames);
                state.render(frames,[&](float target,int size) {
                    std::fill_n(pitch.data()+position,size,target);
                    for(int i=0;i<size;++i)remaining[position+i]=size-i;
                    position+=size;
                });
            }
        }
        static void glide(const OscillatorControlSettings& config,const ReceiverLfoView& lfos,
            Portamento& state,int count,VoiceSpanBuffer& remaining,VoiceControlBuffer& pitch,bool project=false)
        {
            if(config.portamentoDial<0 || !config.applyPortamento)
                std::fill_n(pitch.data(),count,0);
            if(config.portamentoDial<0)return;
            const float seconds=config.portamentoDial==0 ? 0.f : Portamento::timeSeconds(config.portamentoDial);
            if(state.seconds!=seconds || state.duration!=static_cast<int>(static_cast<float>(config.sampleRate)*seconds))
                state.setDuration(seconds,static_cast<int>(config.sampleRate));
            const auto sweep=state.sweep;
            int position=0;
            while(position<count)
            {
                int frames=remaining[position];
                if(config.oscillatorLfo)frames=lfos.oscillatorFrames(position,frames);
                state.render(frames,[&](float control,int size) {
                    if(config.applyPortamento)
                    {
                        if(project && sweep.duration>0 && (sweep.active(position) || control!=0.f))
                            for(int i=0;i<size;++i)pitch[position+i]=sweep.at(position+i+.5);
                        else std::fill_n(pitch.data()+position,size,control);
                    }
                    // FM dispatch is nested inside each glide region. The
                    // existing countdown already describes an unsplit region.
                    if(size!=remaining[position])
                        for(int i=0;i<size;++i)remaining[position+i]=size-i;
                    position+=size;
                });
            }
        }
        struct FmSpan
        {
            bool coarseAtTarget {true};
            bool hasFm {};
        };

        // Common targets for cores with the same envelope, upstream of
        // their independent slew, coarse-pitch and FM phase state.
        struct FmTargets
        {
            std::array<double,256> depth;
            int count=0;
        };

        static FmSpan fm(const OscillatorControlSettings& config,const ReceiverLfoView& lfos,
            FrequencyModulation& state,int count,const VoiceControlBuffer& envelopePitch,
            const VoiceSpanBuffer& remaining,FmControlBuffer& fm,
            OscillatorCoarsePitch* coarse=nullptr,std::array<float,256>* exponents=nullptr,
            const FilterEnvelope::ModulationRamp* fmEnvelope=nullptr,FmTargets* targets=nullptr)
        {
            FmSpan result;
            const double dial=fractionalDial(config.fmAmount);
            int position=0;
            while(position<count)
            {
                int frames=remaining[position];
                double desired;
                if(targets && position<targets->count)
                {
                    frames=1;
                    desired=targets->depth[position];
                }
                else
                {
                    const bool projected=fmEnvelope && fmEnvelope->active(position);
                    float control=config.envelopeFm ? envelopePitch[position] : 0;
                    if(projected)
                    {
                        control=fmEnvelope->levelAt(position+0.5);
                        frames=1;
                    }
                    if(config.fmLfo && lfos.available)
                        for(size_t slot=0;slot<2;++slot)if(ReceiverLfoView::reachesOscillator(lfos.receivers[slot]))
                        {
                            frames=std::min(frames,lfos.remaining[slot][position]);
                            if(lfos.receivers[slot].destination==LfoDestination::Fm)control+=lfos.values[slot][position];
                        }
                    desired=FrequencyModulation::depth(dial,control);
                    if(lfos.fmMidpoints)frames=1;
                    if((projected || lfos.fmMidpoints) && targets)targets->depth[targets->count++]=desired;
                }
                if(coarse!=nullptr)frames=coarse->span(frames,static_cast<int>(config.sampleRate));
                const int start=position;
                state.renderSpans(desired,
                    frames,static_cast<int>(config.sampleRate),
                    [&](double value,int count) {
                        const auto depth=static_cast<float>(value);
                        std::fill_n(fm.data()+position,count,FmControl{depth,state.target!=0});
                        result.hasFm|=depth!=0.0f;
                        position+=count;
                    },coarse!=nullptr,!config.ringMod);
                if(coarse!=nullptr)
                {
                    // Match the exponent written to the buffer. The receiver
                    // can reach its target before refreshing the cached value.
                    result.coarseAtTarget &= coarse->cached==coarse->target;
                    std::fill(exponents->begin()+start,exponents->begin()+position,coarse->cached);
                    coarse->elapsed += std::min(position-start,std::numeric_limits<int>::max()-coarse->elapsed);
                }
            }
            return result;
        }
    };
}
