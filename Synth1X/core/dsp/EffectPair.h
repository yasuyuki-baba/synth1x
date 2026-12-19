#pragma once
#include "DelayKernel.h"
#include "ChorusKernel.h"
#include "EffectControls.h"
#include "EffectSettings.h"
#include "FractionalDial.h"
#include <memory>

namespace synth1x::dsp
{
    // Canonical planar adapter for native dry/send routing. The optional
    // semantic silence flag preserves device tails and retired state.
    class EffectPair
    {
    public:
        void prepare(float rate) noexcept {sampleRate=static_cast<int>(std::clamp(rate,1.0f,384000.0f));reset();}
        void reset() noexcept {delay->reset();chorus.reset();initialized=false;}
        void setFourPointChorus(bool enabled) noexcept {chorus.setFourPointInterpolation(enabled);}
        void setParams(const DelaySettings& d,const ChorusSettings& c,float bpm) noexcept
        {
            if (!std::isfinite(bpm) || bpm <= 0) bpm = 120;
            if (initialized && bpm == tempo && d == lastDelay && c == lastChorus) return;
            if(!initialized || bpm!=tempo || d!=lastDelay)updateDelay(d,bpm);
            if(!initialized || c!=lastChorus)updateChorus(c);
            delay->setEnabled(d.enable);
            chorus.setEnabled(c.enabled);
            lastDelay=d;
            lastChorus=c;
            tempo=bpm;
            initialized=true;
        }
        void process(float* left,float* right,int frames) noexcept
        {
            processInternal(left,right,frames,nullptr);
        }
        void process(float* left,float* right,int frames,bool& silent) noexcept
        {
            processInternal(left,right,frames,&silent);
        }
        std::array<float,2> delayMilliseconds() const noexcept
        {
            return {static_cast<float>(delay->getCurrentLeft()*1000.0/sampleRate),
                    static_cast<float>(delay->getCurrentRight()*1000.0/sampleRate)};
        }
        std::array<uint32_t,9> snapshot() const noexcept
        {
            std::array<uint32_t,9> words {static_cast<uint32_t>(delay->getSilentFrames()),static_cast<uint32_t>(delay->getTailFrames()),
                static_cast<uint32_t>(delay->getWritePosition()),static_cast<uint32_t>(chorus.getSilentFrames()),static_cast<uint32_t>(chorus.getTailFrames()),
                static_cast<uint32_t>(chorus.getReadPosition()),static_cast<uint32_t>(chorus.getWritePosition())};
            const float sine=static_cast<float>(chorus.getPhaseSin()),cosine=static_cast<float>(chorus.getPhaseCos());
            std::memcpy(&words[7],&sine,4);std::memcpy(&words[8],&cosine,4);return words;
        }
    private:
        struct DelayDials
        {
            float time,feedback,level,spread,tone;
            int type;
        };
        struct ChorusDials
        {
            float time,depth,rate,feedback,level;
            int voices;
        };

        static int rounded(float value) noexcept {return static_cast<int>(std::round(value));}

        // Initial configuration applies integer dials. Only send the fractional corrections.
        bool needsUpdate(float dial,float previous) const noexcept
        {
            return initialized ? dial!=previous : dial!=rounded(dial);
        }

        void updateDelay(const DelaySettings& d,float bpm) noexcept
        {
            const DelayDials next{
                .time=fractionalDial(d.time),.feedback=fractionalDial(d.feedback),.level=fractionalDial(d.level),
                .spread=fractionalDial(d.spread),.tone=fractionalDial(d.tone),.type=std::clamp(d.type,0,2)
            };
            const bool timeChanged=next.time!=delayDials.time || bpm!=tempo;
            const bool spreadChanged=next.spread!=delayDials.spread;
            auto seconds=[&]{return interpolateDial(next.time,[&](int value){return EffectControls::delaySeconds(value,bpm);});};
            auto spread=[&]{return interpolateDial(next.spread,[](int value){return EffectControls::spreadSeconds(value);});};

            if(!initialized)
                delay->configure(sampleRate,next.type,seconds(),spread(),rounded(next.feedback),rounded(next.level),rounded(next.tone));
            else if(timeChanged)delay->setTimeSeconds(seconds());
            if(needsUpdate(next.feedback,delayDials.feedback))delay->setFeedbackDial(next.feedback);
            if(needsUpdate(next.level,delayDials.level))delay->setMixDial(next.level);
            if(initialized && next.type!=delayDials.type)delay->setType(next.type);
            if(initialized && spreadChanged)delay->setSpreadSeconds(spread());
            if(needsUpdate(next.tone,delayDials.tone))delay->setToneDial(next.tone);
            if(!initialized || timeChanged || spreadChanged)
            {
                const auto frames=delayFrames(next.time,next.spread,bpm);
                delay->setFrameTargets(frames[0],frames[1]);
            }
            if(!initialized)delay->reset();
            delayDials=next;
        }

        void updateChorus(const ChorusSettings& c) noexcept
        {
            const ChorusDials next{
                .time=fractionalDial(c.time),.depth=fractionalDial(c.depth),.rate=fractionalDial(c.rate),
                .feedback=fractionalDial(c.feedback),.level=fractionalDial(c.level),
                .voices=c.type==1 || c.type==4 ? c.type : 2
            };
            if(!initialized)
                chorus.configure(sampleRate,next.voices,rounded(next.time),rounded(next.depth),
                                 rounded(next.rate),rounded(next.feedback),rounded(next.level));
            else if(next.voices!=chorusDials.voices)chorus.setVoices(next.voices);
            if(needsUpdate(next.time,chorusDials.time))chorus.setTimeDial(next.time);
            if(needsUpdate(next.depth,chorusDials.depth))chorus.setDepthDial(next.depth);
            if(needsUpdate(next.rate,chorusDials.rate))chorus.setRateDial(next.rate);
            if(needsUpdate(next.feedback,chorusDials.feedback))chorus.setFeedbackDial(next.feedback);
            if(needsUpdate(next.level,chorusDials.level))chorus.setLevelDial(next.level);
            if(!initialized)chorus.reset();
            chorusDials=next;
        }

        void processInternal(float* left,float* right,int frames,bool* silent) noexcept
        {
            const bool inputSilent=silent && *silent;bool allSilent=true;
            for(int offset=0;offset<frames;)
            {
                const int count=std::min(256,frames-offset);
                for(int i=0;i<count;++i){dry[2*i]=left[offset+i];dry[2*i+1]=right ? right[offset+i] : left[offset+i];}
                int flag=inputSilent;
                const bool valid=delay->process(dry.data(),send.data(),count,silent ? &flag : nullptr);
                chorus.process(dry.data(),valid ? send.data() : nullptr,count,silent ? &flag : nullptr);
                allSilent=allSilent && flag!=0;
                for(int i=0;i<count;++i)
                {
                    left[offset+i]=right ? dry[2*i] : (dry[2*i]+dry[2*i+1])*.5f;
                    if(right)right[offset+i]=dry[2*i+1];
                }
                offset+=count;
            }
            if(silent)*silent=allSilent;
        }
        std::array<float,2> delayFrames(float time,float spread,float bpm) const noexcept
        {
            const int t0=static_cast<int>(time),t1=std::min(127,t0+1);
            const int s0=static_cast<int>(spread),s1=std::min(127,s0+1);
            auto anchor=[&](int t,int s){
                const float offset=EffectControls::spreadSeconds(s);
                const int left=offset>=0 ? static_cast<int>(static_cast<float>(sampleRate)*offset) : 0;
                const int right=offset<0 ? static_cast<int>(static_cast<float>(sampleRate)*-offset) : 0;
                const int minimum=static_cast<int>(static_cast<float>(sampleRate)*.0001f);
                const auto frames=[&](int extra) {
                    const float seconds=EffectControls::delaySeconds(t,bpm);
                    const int nominal=static_cast<int>(static_cast<float>(sampleRate)*seconds);
                    const int aligned=nominal-nominal%4;
                    return std::clamp(aligned+extra,minimum,131072-256);
                };
                return std::array<float,2>{static_cast<float>(frames(left)),static_cast<float>(frames(right))};
            };
            const auto a=anchor(t0,s0),b=anchor(t0,s1),c=anchor(t1,s0),d=anchor(t1,s1);
            std::array<float,2> result{};
            for(int channel=0;channel<2;++channel)
            {
                const float low=a[channel]+(b[channel]-a[channel])*(spread-s0);
                const float high=c[channel]+(d[channel]-c[channel])*(spread-s0);
                result[channel]=low+(high-low)*(time-t0);
            }
            return result;
        }
        std::unique_ptr<DelayKernel> delay=std::make_unique<DelayKernel>();
        ChorusKernel chorus;
        std::array<float,512> dry {},send {};
        DelaySettings lastDelay;
        ChorusSettings lastChorus;
        DelayDials delayDials {};
        ChorusDials chorusDials {};
        int sampleRate{44100};float tempo{120};bool initialized{};
    };
}
