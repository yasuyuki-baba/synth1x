#pragma once

#include "CompatibleControlCurve.h"
#include "EnvelopeCurve.h"
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace synth1x::dsp
{
    // CEnvelopedObject with CVcf's non-amplitude resolution flag, Win64 0xccc0.
    // Emits signed real targets and exact segment lengths, without a gain ramp.
    class FilterEnvelope
    {
    public:
        enum class Phase { Idle, Attack, Decay, Sustain, Release };
        static float boundedAmount (int baseIndex,float amount) noexcept
        {
            const float headroom=static_cast<float>(1024-baseIndex)*(1.0f/1024.0f);
            return std::clamp(amount,headroom-1.0f,headroom);
        }
        static float boundedAmount(float baseIndex,float amount) noexcept
        {
            return static_cast<float>(compatibleControlCurve(baseIndex,
                [&](int index){return boundedAmount(index,amount);}));
        }
        void configure (int attackFrames,int decayFrames,float peakLevel,float sustainLevel,
                        int releaseFrames,bool negative=false,bool linear=false) noexcept
        {
            const float nextPeak=std::max(0.0f,peakLevel);
            const float nextSustain=std::clamp(sustainLevel,0.0f,nextPeak);
            // Keep normalized real state through every peak edit, independently
            // of whether the stored level/peaks happen to be integer-valued.
            if(phase==Phase::Sustain)level=nextSustain;
            else if(nextPeak!=peak)
            {
                if(peak<=0){level=0;if(phase==Phase::Release)initial=0;}
                else
                {
                    level=level*nextPeak/peak;
                    // Release keeps the real starting level captured by noteOff.
                    // The cutoff receiver slews live edits; rescaling this anchor
                    // would replace the remaining release trajectory.
                }
            }
            const bool wasAD=hasAD() && linearDecay==linear;
            const int oldAttack=attack,oldDecay=decay,oldRelease=release;
            attack=std::max(0,attackFrames);decay=std::max(0,decayFrames);
            release=std::max(0,releaseFrames);peak=nextPeak;
            sustain=nextSustain;inverted=negative;linearDecay=linear;
            if(filterTail>0)
            {
                const bool releasing=phase==Phase::Idle;
                const int oldTime=releasing ? oldRelease : oldDecay;
                const int nextTime=releasing ? release : decay;
                if(oldTime!=nextTime)filterTail=std::max(0,nextTime-(oldTime-filterTail));
            }
            if(!hasAD())projectedRemaining=0;
            else if(!wasAD)
            {
                // A new curve starts at the current native position on a live routing edit.
                if(phase==Phase::Attack)projectedRemaining=double(decay)+std::max(0,attack-counter);
                else if(phase==Phase::Decay)projectedRemaining=std::max(0,decay-counter);
                else projectedRemaining=0;
            }
            else if(projectedRemaining>0 && (oldAttack!=attack || oldDecay!=decay))
            {
                // A time edit keeps the fractional position in the current stage.
                if(projectedRemaining>oldDecay)
                    projectedRemaining=decay+(projectedRemaining-oldDecay)*attack/oldAttack;
                else
                    projectedRemaining=projectedRemaining*decay/oldDecay;
            }
        }
        void reset() noexcept { phase=Phase::Idle;level=initial=0;counter=boundary=step=filterTail=0;projectedRemaining=0; }
        void noteOn() noexcept
        {
            // Retain the projected level even after the native control
            // has reached zero. Only the projected attack uses this position.
            if(hasAD())
                projectedRemaining=decay+attack*(1.0-projectedLevelRatio());
            filterTail=0;
            phase=Phase::Attack;
            // Restart position is discrete metadata; retain the real level.
            const float restartLevel=std::trunc(level);
            counter=level!=0 && peak>0 ? static_cast<int>(static_cast<float>(attack)*restartLevel/peak) : 0;
        }
        void noteOff() noexcept
        {
            if(phase==Phase::Idle || phase==Phase::Release)return;
            phase=Phase::Release;filterTail=0;projectedRemaining=0;initial=level;counter=boundary=0;updateResolution();
        }
        bool isActive() const noexcept { return phase!=Phase::Idle; }
        Phase getPhase() const noexcept { return phase; }
        float signedLevel() const noexcept { return inverted ? -level : level; }
        float getLevel() const noexcept { return level; }
        int getCounter() const noexcept { return counter; }
        int getBoundary() const noexcept { return boundary; }
        int getStep() const noexcept { return step; }

        // The native receiver may truncate to sustain or zero before the
        // nominal end. Only the audible filter curve runs out that tail.
        struct FilterCurve
        {
            int untilPeak{},attack{},decay{};
            float peak{},sustain{};

            float levelAt(double frame) const noexcept
            {
                const double elapsed=frame-untilPeak;
                if(elapsed<0 && attack>0)return float(peak*(1.+elapsed/attack));
                if(elapsed>=decay || peak==sustain || decay==0)return sustain;
                const double t=elapsed/decay;
                return float(sustain+(peak-sustain)*(1.-t)*std::exp(-8.*t));
            }
        };
        FilterCurve filterCurve() const noexcept
        {
            const float sign=inverted ? -1.f : 1.f;
            if(phase==Phase::Release || phase==Phase::Idle)
            {
                if(phase==Phase::Idle && !filterTail)return {};
                return {phase==Phase::Release ? -counter : filterTail-release,0,release,sign*initial,0.f};
            }
            const int left=phase==Phase::Attack ? std::max(0,attack-counter)
                : phase==Phase::Decay ? -counter : filterTail-decay;
            return {left,attack,decay,sign*peak,sign*sustain};
        }

        // A single snapshot covers a render span at any quality setting.
        // Measure time relative to the peak, including fractional retriggers.
        struct ModulationRamp
        {
            double untilPeak{};
            int attack{},decay{};
            float target{};
            bool linear{},holdZero{};
            bool operator==(const ModulationRamp&) const = default;
            bool active(int frame) const noexcept { return holdZero || frame<untilPeak+decay; }

            float levelAt(double frame) const noexcept
            {
                const double elapsed=frame-untilPeak;
                if(elapsed<0 && attack>0)return float(target*(1.+elapsed/attack));
                if(elapsed>=decay || !decay)return 0.f;
                const double t=elapsed/decay;
                return float(target*(1.-t)*(linear ? 1. : std::exp(-8.*t)));
            }
        };
        ModulationRamp modulationRamp() const noexcept
        {
            if(peak<=0.f || !hasAD())return {};
            const double left=projectedRemaining-decay;
            const bool hold=(phase==Phase::Attack && left<std::max(0,attack-counter))
                || (phase==Phase::Decay && left< -counter);
            if(projectedRemaining<=0 && !hold)return {};
            return {left,attack,decay,inverted ? -peak : peak,linearDecay,hold};
        }

        template <typename Segment>
        void render (int frames,Segment&& segment) noexcept
        {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
            if(projectedRemaining>0.0)projectedRemaining=std::max(0.0,projectedRemaining-frames);
            if(phase==Phase::Attack)
            {
                const int stride=attackStride();
                while(frames>0 && counter<attack)
                {
                    const int count=std::min({frames,stride,attack-counter});
                    level=std::min(peak,compatibleControlCurve(peak,[&](int top) {
                        return std::trunc(static_cast<float>(counter+count)*top/attack);
                    }));
                    segment(inverted ? -level : level,count);
                    counter+=count;frames-=count;
                }
                if(counter>=attack || level>=peak)
                {
                    phase=Phase::Decay;level=peak;counter=boundary=0;updateResolution();
                }
                else return;
            }
            if(phase==Phase::Decay || phase==Phase::Release)
            {
                const bool releasing=phase==Phase::Release;
                const int duration=releasing ? release : decay;
                const float end=releasing ? 0 : sustain;
                const float start=releasing ? initial : peak;
                while(frames>0 && counter<duration && level>end)
                {
                    const int count=std::min({frames,step,duration-counter});
                    if(linearDecay && !releasing)
                    {
                        level=std::max(end,start-compatibleControlCurve(start-end,[&](int range) {
                            return linearEnvelopeKnot(range,counter+count,duration);
                        }));
                    }
                    else
                    {
                        level=compatibleControlCurve(start-end,[&](int range) {
                            return exponentialEnvelopeKnot(range,duration-counter-count,duration);
                        })+end;
                    }
                    segment(inverted ? -level : level,count);
                    counter+=count;frames-=count;
                    if(counter>=boundary)updateResolution();
                }
                if(counter>=duration || level<=end)
                {
                    filterTail=std::max(0,duration-counter);
                    if(releasing){phase=Phase::Idle;level=0;}
                    else
                    {
                        phase=Phase::Sustain;level=sustain;counter=0;
                    }
                }
                else return;
            }
            if(filterTail>0)filterTail=std::max(0,filterTail-frames);
            if(frames>0)segment(phase==Phase::Sustain ? (inverted ? -sustain : sustain) : 0,frames);
        }

    private:
        bool hasAD() const noexcept
        {
            return sustain==0.f && release==0;
        }

        double projectedLevelRatio() const noexcept
        {
            if(projectedRemaining>decay)return 1.0-(projectedRemaining-decay)/attack;
            if(projectedRemaining<=0)return 0;
            const double remaining=projectedRemaining/decay;
            return linearDecay ? remaining : remaining*std::exp(8.0*(remaining-1.0));
        }

        int attackStride() const noexcept
        {
            return std::max(1,static_cast<int>(attack/std::max(1.0f,peak)));
        }

        int decayUnit() const noexcept
        {
            return static_cast<int>(decay/std::max(1.f,peak-sustain));
        }
        static int initialDecayStride(int unit) noexcept { return std::max(1,unit/9); }

        void updateResolution() noexcept
        {
            const int duration=phase==Phase::Decay ? decay : release;
            const int unit=phase==Phase::Decay ? decayUnit() : static_cast<int>(release/std::max(1.f,initial));
            if(linearDecay){boundary=duration;step=std::max(1,unit);return;}
            if(boundary>=duration/2){boundary=duration;step=unit*5;}
            else if(boundary>=duration/3){boundary=duration/2;step=unit*2;}
            else if(boundary>=duration/4){boundary=duration/3;step=unit;}
            else if(boundary>=duration/10){boundary=duration/4;step=unit/4;}
            else if(boundary>=duration/20){boundary=duration/10;step=unit/6;}
            else {boundary=duration/20;step=initialDecayStride(unit);}
            step=std::max(1,step);
        }
        int filterTail{};
        Phase phase {Phase::Idle};
        int attack {},decay {},release {},counter {},boundary {},step {};
        float peak {},sustain {},level {},initial {};
        bool inverted {},linearDecay {};
        // Total attack and decay frames left, including the fractional tail.
        double projectedRemaining{};
    };
}
