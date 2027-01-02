#include "OscillatorAudioRenderer.h"
#include "FrequencyModulation.h"
#include <type_traits>

namespace synth1x::dsp
{
    using Levels=std::array<float,OversamplingSettings::factors.back()>;

    // Use one branch per frame on linear segments so the compiler can
    // vectorize the independent samples. Preserve the original division.
    static void sampleLevels(Levels& levels,const FilterEnvelope::ModulationRamp& ramp,
                             int position,int factor,double offset)
    {
        const double dt=1./factor;
        const auto at=[&](int k){return position+(k+offset)*dt;};
        const bool attack=at(factor-1)<ramp.untilPeak && ramp.attack>0;
        const bool decay=ramp.linear && at(0)>=ramp.untilPeak && at(factor-1)-ramp.untilPeak<ramp.decay;
        if(attack || decay)
        {
            const double duration=attack ? ramp.attack : -ramp.decay;
            for(int k=0;k<factor;++k)
                levels[k]=float(ramp.target*(1.+(at(k)-ramp.untilPeak)/duration));
        }
        else for(int k=0;k<factor;++k)levels[k]=ramp.levelAt(at(k));
    }

    // On a monotonic span, the first and last controls bound every sample.
    // Reuse the two calibrated knots only when the whole span fits one interval.
    template<typename T,class Map,class Store>
    static void mapLevels(const Levels& levels,int factor,T base,int limit,bool monotone,Map map,Store store)
    {
        const T low=std::floor(base+levels[0]);
        const T last=base+levels[factor-1];
        if(monotone && low>=-limit && low<limit && last>=low && last<low+1)
        {
            const T first=map(int(low));
            const T delta=map(int(low)+1)-first;
            for(int k=0;k<factor;++k)store(k,first+delta*((base+levels[k])-low));
        }
        else for(int k=0;k<factor;++k)store(k,map(base+levels[k]));
    }

    static void preparePulseFrame(OscillatorAudioRenderer::ModulationFrame& frame,int position,int factor,
        float dial,float base,const float* projected,float held,const FilterEnvelope::ModulationRamp* ramp)
    {
        const float lo=projected ? base+projected[2*position] : base;
        const float hi=projected ? base+projected[2*position+1] : base;
        if(!ramp)
            PulseWidthRead::prepareRamp(frame.widths.data(),factor,
                ModulationEnvelope::pulseWidthForDial(dial,lo+held),ModulationEnvelope::pulseWidthForDial(dial,hi+held));
        else if(lo==0.f && hi==0.f && dial==std::floor(dial))
        {
            Levels levels;
            sampleLevels(levels,*ramp,position,factor,1.);
            mapLevels(levels,factor,0.f,128,ramp->untilPeak<=position || ramp->untilPeak>position+1,
                [&](float c){return ModulationEnvelope::pulseWidthForDial(dial,c);},
                [&](int k,float bins){frame.widths[k]=PulseWidthRead::prepare(bins);});
        }
        else for(int k=0;k<factor;++k)
        {
            const float u=(k+1.f)/factor;
            const float lfo=lo*(1.f-u)+hi*u;
            const float control=lfo+ramp->levelAt(position+double(u));
            frame.widths[k]=PulseWidthRead::prepare(ModulationEnvelope::pulseWidthForDial(dial,control));
        }
        frame.position=position;
    }

    void OscillatorAudioRenderer::processRamp(OscillatorSection& oscillator,const OscillatorAudioSettings& config,
        const OscillatorAudioInput& input,const ReceiverLfoView& lfos,int position,
        const synth1x::WaveTableBank* bank,float* frame,int factor,const FilterEnvelope::ModulationRamp* ramp,
        bool movePulse,ModulationFrame* shared)
    {
        auto native=sectionInput(oscillator,config,input,lfos,position,bank);
        const PulseWidthRead::Coordinate* widths=nullptr;
        ModulationFrame local;
        if(movePulse)
        {
            if(!config.pulseEnvelope && lfos.pulseWidths && input.pulseControl==0.f)
                widths=lfos.pulseWidths+position*factor;
            else
            {
                // Only the projected envelope is common. The held input and
                // the FM drive still belong to each individual oscillator.
                const auto* envelope=config.pulseEnvelope ? ramp : nullptr;
                auto& pulse=shared && envelope && input.pulseControl==0.f ? *shared : local;
                if(pulse.position!=position)
                {
                    const float* projected=config.pulseReceiver ? lfos.pulseEndpoints : nullptr;
                    const float base=projected ? input.pulseControl : pulseControl(config,input,lfos,position);
                    preparePulseFrame(pulse,position,factor,fractionalDial(config.pulseWidth),base,
                        projected,config.pulseEnvelope ? input.envelope : 0.f,envelope);
                }
                widths=pulse.widths.data();
            }
        }
        if(!ramp || config.pulseEnvelope)
            return oscillator.processPulseRamp(frame,factor,native,widths);

        const bool pitch=config.pitchEnvelope;
        const bool fm=input.fm.depth>0.f && !input.ring && config.fmEnvelopeDial>=0.f;
        if(!pitch && !fm)
        {
            if(widths)return oscillator.processPulseRamp(frame,factor,native,widths);
            return oscillator.processFrame(frame,factor,native);
        }

        // Detune and glide stay with each core. Common FM offsets also
        // require the same current depth, since the slew bounds the offsets.
        auto& modulation=shared ? *shared : local;
        if(modulation.envelopePosition!=position)
        {
            sampleLevels(modulation.levels,*ramp,position,factor,.5);
            modulation.envelopePosition=position;
            modulation.depthBound=-1.f;
        }
        const auto& levels=modulation.levels;
        auto& values=modulation.offsets;
        const double dt=1./factor;
        const bool monotone=ramp->untilPeak<=position || ramp->untilPeak>position+1;
        double sum=0.;
        if(pitch)
        {
            const float base=config.pitchReceiver
                ? input.secondPitch+(config.secondTracksKeyboard ? input.glidePitch : 0.f) : 0.f;
            mapLevels(levels,factor,base,ModulationEnvelope::pitchLimit,monotone,
                [&](float c){return ModulationEnvelope::pitchFrequency(input.secondFrequency,c);},
                [&](int k,float hz){values[k]=sum;sum+=hz;});
            const double mean=sum*dt;
            native.secondFrequency=float(mean);
            native.secondPitch=0.f;
            const double scale=double(kPhaseScale27)*dt/oscillator.sampleRate;
            for(int k=0;k<factor;++k)values[k]=(values[k]-mean*k)*scale;
        }
        else if(modulation.depthBound!=input.fm.depth)
        {
            float held=0.f;
            if(lfos.available)for(size_t k=0;k<2;++k)
                if(lfos.receivers[k].enabled && lfos.receivers[k].destination==LfoDestination::Fm)
                    held+=lfos.values[k][position];
            const double dial=fractionalDial(config.fmEnvelopeDial);
            mapLevels(levels,factor,double(held),512,monotone && dial==std::floor(dial),
                [&](auto c) -> double {
                    if constexpr(std::is_same_v<decltype(c),int>)return FrequencyModulation::depth(int(dial),c);
                    else return FrequencyModulation::depth(dial,c);
                },
                [&](int k,double depth){values[k]=depth;sum+=depth;});
            const double mean=sum*dt;
            modulation.depthBound=input.fm.depth;
            const double bound=input.fm.depth;
            for(int k=0;k<factor;++k)values[k]=std::clamp(values[k]-mean,-bound,bound);
        }
        oscillator.processModulatedFrame(frame,factor,native,widths,values.data(),pitch);
    }
}
