#pragma once
#include "SilenceGate.h"
#include "StereoFloat.h"
#include <algorithm>
#include <array>
#include <cmath>
#include "FractionalDial.h"
#include "ControlTables.h"

namespace synth1x::dsp
{
    // Win64 CPhaser stereo wrapper/kernel 0x16960/0x16a20.
    class Phaser
    {
    public:
        void prepare(float rate,bool preserve=false) noexcept
        {
            sampleRate=static_cast<int>(rate);frequencyScale=4.0f/static_cast<float>(sampleRate);
            silenceGate.prepare(rate,.025f,preserve);
            if(!preserve)
            {
                stages={};feedbackState={};frequency=200;factor=0;minimum=200;maximum=10000;speed=.5f;
                feedback=.7f;pairs=1;depthDial=rateDial=feedbackDial=-1;
            }
            updateFactor();
        }
        void setDepth(float dial) noexcept
        {
            depthDial=std::clamp(dial,0.0f,127.0f);
            maximum=interpolateDial(depthDial,maximumForDial);
            minimum=interpolateDial(depthDial,minimumForDial);
            if(frequency==0)frequency=minimum;
            updateFactor();
        }
        void setRate(float dial) noexcept
        {
            rateDial=std::clamp(dial,0.0f,127.0f);
            speed=interpolateDial(rateDial,speedForDial);
            updateFactor();
        }
        void setFeedback(float dial) noexcept
        {
            feedbackDial=std::clamp(dial,0.0f,127.0f);feedback=static_cast<float>(feedbackDial-64)*(1.0f/64.0f)*.99f;
        }
        void setPairs(int value) noexcept {pairs=std::clamp(value,1,6);}
        void setDials(float depth,float rate,float fb,int count) noexcept
        {
            if(depth!=depthDial)setDepth(depth);
            if(rate!=rateDial)setRate(rate);
            if(fb!=feedbackDial)setFeedback(fb);
            setPairs(count);
        }
        void process(float* left,float* right,int frames) noexcept
        {
            bool silent=false;process(left,right,frames,silent);
        }
        // The upstream graph supplies a semantic silence flag. Zero-valued
        // samples alone do not establish silence while a voice is rendering.
        void process(float* left,float* right,int frames,bool& silent) noexcept
        {
            if(!silenceGate.process(left,right,frames,silent,0.0f))return;
            processActive(left,right,frames);
        }
        std::array<int,2> silenceSnapshot() const noexcept {return silenceGate.snapshot();}
        std::array<float,8> snapshot() const noexcept {return {minimum,maximum,speed,feedback,frequencyScale,frequency,factor,leftFeedback()};}
    private:
        template<class Sample>
        struct Stage
        {
            Sample a{},b{};
            Sample process(Sample value,float coefficient) noexcept
            {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
                const auto first=a-value*coefficient;
                const auto product=first*coefficient;
                a=product+value;
                value=b-product;
                b=value*coefficient+first;
                return value;
            }
        };
        void processActive(float* left,float* right,int frames) noexcept
        {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
            if((frequency>maximum && factor>1.0f) || (frequency<minimum && factor<1.0f))factor=sweepFactor(factor<1.0f);
            auto previous=feedbackState;
            for(int i=0;i<frames;++i)
            {
                frequency*=factor;
                const float f=frequency*frequencyScale,coefficient=(1.0f-f)/(f+1.0f);
#if SYNTH1X_STEREO_SIMD
                const StereoFloat input(left[i],right ? right[i] : left[i]);
                auto value=previous*feedback+input;
                for(int pair=0;pair<pairs;++pair)value=stages[pair].process(value,coefficient);
                previous=value;
                const auto values=value.read();
#else
                std::array<float,2> values{previous[0]*feedback+left[i],previous[1]*feedback+(right ? right[i] : left[i])};
                for(int pair=0;pair<pairs;++pair)for(int channel=0;channel<2;++channel)
                    values[channel]=stages[pair][channel].process(values[channel],coefficient);
                previous=values;
#endif
                left[i]=left[i]*.5f+values[0]*.5f;
                if(right)right[i]=right[i]*.5f+values[1]*.5f;
            }
            feedbackState=previous;
        }
        // The sweep's multiplicative steps are calibrated control words. Keep
        // their integer knots before interpolation; audio histories remain Float32.
        static float maximumForDial(int dial) noexcept
        {return std::pow(10.0f,dial*(1.0f/127.0f))*1000.0f;}
        static float minimumForDial(int dial) noexcept
        {return std::pow(10.0f,(127-dial)*(1.0f/127.0f))*100.0f;}
        static float speedForDial(int dial) noexcept
        {return phaserSpeedWords[static_cast<size_t>(std::clamp(dial,0,127))];}
        float factorWord(float low,float high,float rate,bool rising) const noexcept
        {
            const float logarithm=std::log(static_cast<float>(high)/static_cast<float>(low));
            const float halfPeriod=(static_cast<float>(sampleRate)/static_cast<float>(rate))*.5f;
            const float next=std::exp(logarithm/halfPeriod);
            return rising ? next : 1.0f/next;
        }
        float sweepFactor(bool rising) const noexcept
        {
            if(depthDial<0 || rateDial<0)
                return factorWord(minimum,maximum,speed,rising);
            return interpolateDial(depthDial,[&](int depth) {
                return interpolateDial(rateDial,[&](int rate) {
                    return factorWord(minimumForDial(depth),maximumForDial(depth),speedForDial(rate),rising);
                });
            });
        }
        void updateFactor() noexcept {factor=sweepFactor(factor>1.0f);}
#if SYNTH1X_STEREO_SIMD
        std::array<Stage<StereoFloat>,6> stages {};
        StereoFloat feedbackState;
        float leftFeedback() const noexcept {return feedbackState.read()[0];}
#else
        std::array<std::array<Stage<float>,2>,6> stages {};
        std::array<float,2> feedbackState {};
        float leftFeedback() const noexcept {return feedbackState[0];}
#endif
        SilenceGate silenceGate;
        int sampleRate=44100,pairs=1;
        float depthDial=-1,rateDial=-1,feedbackDial=-1;
        float minimum=200,maximum=10000,speed=.5f,feedback=.7f,frequencyScale=0,frequency=200,factor=0;
    };
}
