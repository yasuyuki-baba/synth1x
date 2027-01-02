#pragma once
#include <algorithm>
#include <cmath>
#include "StereoFloat.h"

#if defined(SYNTH1X_STEREO_STRICT_FP) && defined(__GNUC__) && !defined(__clang__)
#pragma GCC push_options
#pragma GCC optimize ("fp-contract=off")
#endif

namespace synth1x::dsp
{
    // CVcf LP24 kernel, Win64 RVA 0x390b0. Voice routing selects native cutoff
    // scheduling, post-filter gain and output Tone together.
    class Lp24Kernel
    {
    public:
        void prepare (int rate, bool preserveState = false) noexcept
        {
            sampleRate=rate;
            smoothing=1.0f-static_cast<float>(std::pow(0.020000000000000018,1.0/(rate*0.001)));
            if (!preserveState) reset();
            else { lastIndex=-1; lastResonance=-1; }
        }
        void reset() noexcept
        {
            std::fill_n(stage,4,0.0f); std::fill_n(previous,4,0.0f);
            initialized=false; lastIndex=-1; lastResonance=-1;
        }
        void configure (float index,float resonance) noexcept
        {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
            index=std::clamp(index,0.0f,1023.0f);
            if(index==lastIndex && resonance==lastResonance)return;
            clipping=static_cast<float>(resonance)>0.9f;
            if(index!=lastIndex)
            {
                // Coefficient preparation keeps its double intermediates; storage and recurrence stay Float32.
                const float exponent=static_cast<float>(index)*(1.0f/1024.0f);
                const float frequency=static_cast<float>(std::exp(std::log(1066.6666666666667)*static_cast<double>(exponent))*15.0);
                // Above-Nyquist source cutoffs cannot be represented at low rates.
                // Keep the same recurrence with its pole strictly inside the unit
                // circle rather than switching to another filter implementation.
                const float f=std::min((frequency*2.0f)/static_cast<float>(sampleRate),1.0f);
                const float poleLimit=std::nextafter(1.0f,0.0f);
                targetA=std::clamp(static_cast<float>((static_cast<double>(f)*3.6-(static_cast<double>(f)*1.6)*f)-1.0),-poleLimit,poleLimit);
                targetB=(targetA+1.0f)*0.5f;
                const float square=(f*2.5f)*f;
                double shape=static_cast<double>(f)*4.3-static_cast<double>(square);
                shape-=1.0;shape+=1.0;
                feedbackBase=static_cast<float>(std::exp((1.0-shape*0.5)*1.386249));
            }
            lastIndex=index;lastResonance=resonance;
            targetFeedback=feedbackBase*resonance;
            if(!initialized){a=targetA;b=targetB;feedback=targetFeedback;initialized=true;}
        }
        template<class Sample>
        struct Targets { Sample pole,gain,feedback; };
        Targets<float> targets() const noexcept { return {targetA,targetB,targetFeedback}; }

        float process (float input) noexcept {return processAt(input,targets());}
        float processAt(float input,Targets<float> target) noexcept
        {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
            return step(input,stage,previous,a,b,feedback,smoothing,target.pole,target.gain,target.feedback,
                        [this](float value){return clipping ? std::clamp(value,-20.0f,20.0f) : value;});
        }
#if SYNTH1X_STEREO_SIMD
        Targets<StereoFloat> pairedTargets(const Lp24Kernel& other) const noexcept
        {
            return {{targetA,other.targetA},{targetB,other.targetB},{targetFeedback,other.targetFeedback}};
        }
        template<class WriteFrame>
        void processPair(Lp24Kernel& other,const float* first,const float* second,int frames,WriteFrame write) noexcept
        {
            const auto target=pairedTargets(other);
            processPairAt(other,first,second,frames,write,[target](int) {return target;});
        }
        template<class WriteFrame,class ReadTargets>
        void processPairAt(Lp24Kernel& other,const float* first,const float* second,int frames,
                           WriteFrame write,ReadTargets readTargets) noexcept
        {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
            StereoFloat stages[4],inputs[4];
            for(int i=0;i<4;++i)
            {
                stages[i]={stage[i],other.stage[i]};
                inputs[i]={previous[i],other.previous[i]};
            }
            StereoFloat pole(a,other.a),gain(b,other.b),resonance(feedback,other.feedback);
            const StereoFloat smooth(smoothing,other.smoothing);
            const bool clipOutput=clipping || other.clipping;
            const auto clip=StereoFloat::mask(clipping,other.clipping);
            for(int frame=0;frame<frames;++frame)
            {
                const auto target=readTargets(frame);
                const auto output=step(StereoFloat(first[frame],second[frame]),stages,inputs,
                    pole,gain,resonance,smooth,target.pole,target.gain,target.feedback,[clip,clipOutput](StereoFloat value) {
                        return clipOutput ? StereoFloat::select(clip,value.clamped(-20.0f,20.0f),value) : value;
                    }).read();
                write(frame,output[0],output[1]);
            }
            const auto unpack=[](StereoFloat source,float& first,float& second) {
                const auto values=source.read();first=values[0];second=values[1];
            };
            for(int i=0;i<4;++i)
            {
                unpack(stages[i],stage[i],other.stage[i]);
                unpack(inputs[i],previous[i],other.previous[i]);
            }
            unpack(pole,a,other.a);unpack(gain,b,other.b);unpack(resonance,feedback,other.feedback);
        }
#endif
        void copyState (float* output) const noexcept
        {
            std::copy_n(stage,4,output);std::copy_n(previous,4,output+4);
            output[8]=targetA;output[9]=targetB;output[10]=targetFeedback;
            output[11]=a;output[12]=b;output[13]=feedback;
        }
        float getA() const noexcept{return targetA;}
        float getB() const noexcept{return targetB;}
        float getFeedback() const noexcept{return targetFeedback;}
    private:
        template<class Sample,class Clip>
        static Sample step(Sample input,Sample (&stage)[4],Sample (&previous)[4],Sample& a,Sample& b,Sample& feedback,
                           Sample smoothing,Sample targetA,Sample targetB,Sample targetFeedback,Clip clip) noexcept
        {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
            Sample value=input-stage[3]*feedback;
            for(int i=0;i<4;++i)
            {
                const Sample oldInput=value;
                value=(value+previous[i])*b-stage[i]*a;
                previous[i]=oldInput;stage[i]=value;
            }
            stage[3]=value=clip(value);
            a+=(targetA-a)*smoothing;b+=(targetB-b)*smoothing;
            feedback+=(targetFeedback-feedback)*smoothing;
            return value;
        }

        int sampleRate {44100}; float lastIndex {-1}; float lastResonance {-1};
        float stage[4] {},previous[4] {},smoothing {},a {},b {},feedback {};
        float feedbackBase{},targetA {},targetB {},targetFeedback {}; bool initialized {},clipping {};
    };
}

#if defined(SYNTH1X_STEREO_STRICT_FP) && defined(__GNUC__) && !defined(__clang__)
#pragma GCC pop_options
#endif
