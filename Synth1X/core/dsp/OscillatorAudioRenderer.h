#pragma once
#include "OscillatorSection.h"
#include "ReceiverControls.h"

namespace synth1x::dsp
{
    struct OscillatorAudioSettings
    {
        bool secondTracksKeyboard {},pitchReceiver {},pitchEnvelope {},pulseReceiver {},pulseEnvelope {};
        float pulseWidth {};
        int subWave {},subOctave {-1};
        bool correctFmPhase {};
        float fmEnvelopeDial {-1.f};
    };
    struct OscillatorAudioInput
    {
        float firstFrequency {},secondFrequency {},pulseWidth {},mix {},subGain {};
        bool sync {},ring {};
        float firstPitch {},secondPitch {},glidePitch {},envelope {};
        FmControl fm {};
        float pulseControl {};
    };
    struct OscillatorAudioRenderer
    {
        static std::array<float,2> pitchAt(const ReceiverLfoView& lfos,int i)
        {
            std::array<float,2> result{};
            if(lfos.available)for(size_t slot=0;slot<2;++slot)
            {
                const auto receiver=lfos.receivers[slot];
                if(!receiver.enabled)continue;
                const float value=lfos.values[slot][i];
                if(receiver.destination==LfoDestination::BothOscillators)result[0]+=value;
                if(receiver.destination==LfoDestination::Oscillator2 ||
                   receiver.destination==LfoDestination::BothOscillators)result[1]+=value;
            }
            return result;
        }

        // The staged FM and coarse receivers have been checked for the span.
        static void renderFixedRuns(OscillatorSection& oscillator,const OscillatorAudioSettings& config,
            OscillatorAudioInput input,const ReceiverLfoView& lfos,const VoiceControlBuffer& glide,
            int bend,const WaveTableBank* bank,float* output,int count,const FmControl* coupledFm,
            const float* envelope,const int* remaining)
        {
            // Envelope and portamento already partition the control buffer into
            // constant runs. A receiver can introduce an earlier LFO boundary.
            for(int begin=0;begin<count;)
            {
                const int end=begin+lfos.oscillatorFrames(begin,remaining[begin]);
                const auto pitch=pitchAt(lfos,begin);
                input.firstPitch=pitch[0]+bend;
                input.secondPitch=pitch[1]+bend;
                input.glidePitch=glide[begin];
                // The oscillator can reuse the envelope buffer once this run's input has been read.
                if(envelope)input.envelope=envelope[begin];
                const auto frame=sectionInput(oscillator,config,input,lfos,begin,bank);
                if(coupledFm)oscillator.renderCoupledRun(output+begin,end-begin,frame,coupledFm+begin);
                else oscillator.renderFixedSpan(output+begin,end-begin,frame);
                begin=end;
            }
        }

        static float pulseControl(const OscillatorAudioSettings& config,const OscillatorAudioInput& input,
                                  const ReceiverLfoView& lfos,int position)
        {
            float pulse=input.pulseControl;
            if(config.pulseReceiver && lfos.available)
                for(size_t slot=0;slot<2;++slot)
                    if(lfos.receivers[slot].enabled && lfos.receivers[slot].destination==LfoDestination::PulseWidth)
                        pulse+=lfos.values[slot][position];
            return pulse;
        }

        static OscillatorSection::Input sectionInput(OscillatorSection& oscillator,const OscillatorAudioSettings& config,
            const OscillatorAudioInput& input,const ReceiverLfoView& lfos,int position,const WaveTableBank* bank)
        {
            float firstFrequency=input.firstFrequency,secondFrequency=input.secondFrequency;
            float firstPitch=input.firstPitch+input.glidePitch;
            float secondPitch=input.secondPitch+(config.secondTracksKeyboard ? input.glidePitch : 0);
            if(config.pitchEnvelope)
            {
                const float control=input.envelope;
                if(config.pitchReceiver)
                {
                    secondPitch+=control;
                }
                else
                {
                    secondFrequency=ModulationEnvelope::pitchFrequency(secondFrequency,control);
                }
            }
            float pulse=pulseControl(config,input,lfos,position);
            if(config.pulseEnvelope)pulse+=input.envelope;
            const float width=config.pulseReceiver || config.pulseEnvelope
                ? config.pulseWidth : input.pulseWidth;
            return {
                .firstFrequency=firstFrequency, .secondFrequency=secondFrequency,
                .pulseWidth=input.pulseWidth, .mix=input.mix, .fmDepth=input.fm.depth,
                .sync=input.sync, .ring=input.ring, .subGain=input.subGain,
                .subShape=config.subWave, .subOctave=config.subOctave, .bank=bank,
                .pulseWidthBins=oscillator.resolvePulseWidth(width,pulse),
                .firstPitch=firstPitch, .secondPitch=secondPitch,
                .pitchReceiver=config.pitchReceiver, .correctFmPhase=config.correctFmPhase,
                .fmTargetActive=input.fm.targetActive
            };
        }

        static float process(OscillatorSection& oscillator,const OscillatorAudioSettings& config,
            const OscillatorAudioInput& input,const ReceiverLfoView& lfos,int position,
            const synth1x::WaveTableBank* bank,float* frame=nullptr,int factor=1)
        {
            const auto oscillatorInput=sectionInput(oscillator,config,input,lfos,position,bank);
            if(frame)
            {
                oscillator.processFrame(frame,factor,oscillatorInput);
                return frame[0];
            }
            return oscillator.processSample(oscillatorInput);
        }

        // Shared only within a voice span with identical per-core envelope trajectories.
        struct ModulationFrame
        {
            std::array<PulseWidthRead::Coordinate,OversamplingSettings::factors.back()> widths;
            int position{-1},envelopePosition{-1};
            std::array<float,OversamplingSettings::factors.back()> levels;
            std::array<double,OversamplingSettings::factors.back()> offsets;
            float depthBound{};
        };

        static void processRamp(OscillatorSection& oscillator,const OscillatorAudioSettings& config,
            const OscillatorAudioInput& input,const ReceiverLfoView& lfos,int position,
            const synth1x::WaveTableBank* bank,float* frame,int factor,const FilterEnvelope::ModulationRamp* ramp,
            bool movePulse,ModulationFrame* shared);

        static float process(OscillatorSection& oscillator,const OscillatorAudioSettings& config,
            const OscillatorAudioInput& input,const ReceiverLfoView& lfos,int position,
            const synth1x::WaveTableBank* bank,float* frame,int factor,const FilterEnvelope::ModulationRamp* ramp,
            ModulationFrame* shared=nullptr)
        {
            const bool envelope=ramp && ramp->active(position);
            const bool movePulse=((config.pulseEnvelope && envelope) || (config.pulseReceiver && lfos.pulseEndpoints))
                && (oscillator.params.osc1Wave==1 || oscillator.params.osc2Wave==1);
            if(!frame || factor<=1 || (!movePulse && (!envelope || config.pulseEnvelope)))
                return process(oscillator,config,input,lfos,position,bank,frame,factor);
            processRamp(oscillator,config,input,lfos,position,bank,frame,factor,envelope ? ramp : nullptr,movePulse,shared);
            return frame[0];
        }
    };
}
