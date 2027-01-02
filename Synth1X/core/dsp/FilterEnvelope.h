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
            const bool wasAD=hasExponentialAD();
            const int oldAttack=attack,oldDecay=decay;
            attack=std::max(0,attackFrames);decay=std::max(0,decayFrames);
            release=std::max(0,releaseFrames);peak=nextPeak;
            sustain=nextSustain;inverted=negative;linearDecay=linear;
            if(!hasExponentialAD())pulseRemaining=0;
            else if(!wasAD)
            {
                // Switching from linear FM to PWM can happen mid-note.
                if(phase==Phase::Attack)pulseRemaining=double(decay)+std::max(0,attack-counter);
                else if(phase==Phase::Decay)pulseRemaining=std::max(0,decay-counter);
            }
            else if(pulseRemaining>0 && (oldAttack!=attack || oldDecay!=decay))
            {
                // A time edit keeps the fractional position in the current stage.
                if(pulseRemaining>oldDecay)
                    pulseRemaining=decay+(pulseRemaining-oldDecay)*attack/oldAttack;
                else
                    pulseRemaining=pulseRemaining*decay/oldDecay;
            }
        }
        void reset() noexcept { phase=Phase::Idle;level=initial=0;counter=boundary=step=0;pulseRemaining=0; }
        void noteOn() noexcept
        {
            // Preserve the audible PWM level even after the native control
            // has reached zero. Only the projected attack uses this position.
            if(hasExponentialAD())
                pulseRemaining=decay+attack*(1.0-pulseLevelRatio());
            phase=Phase::Attack;
            // Restart position is discrete metadata; retain the real level.
            const float restartLevel=std::trunc(level);
            counter=level!=0 && peak>0 ? static_cast<int>(static_cast<float>(attack)*restartLevel/peak) : 0;
        }
        void noteOff() noexcept
        {
            if(phase==Phase::Idle || phase==Phase::Release)return;
            phase=Phase::Release;pulseRemaining=0;initial=level;counter=boundary=0;updateResolution();
        }
        bool isActive() const noexcept { return phase!=Phase::Idle; }
        Phase getPhase() const noexcept { return phase; }
        float signedLevel() const noexcept { return inverted ? -level : level; }
        float getLevel() const noexcept { return level; }
        int getCounter() const noexcept { return counter; }
        int getBoundary() const noexcept { return boundary; }
        int getStep() const noexcept { return step; }

        // Snapshot the audible trajectory before the native control pass.
        // A negative decay start means that the previous span began the sweep.
        struct ModulationRamp
        {
            int first,duration;
            float target;
            int decayStart{},decayLength{};
            float fraction{};
            bool holdZero{};
            bool operator==(const ModulationRamp&) const = default;

            bool inDecay(int frame) const noexcept
            {
                return frame>=decayStart && frame<int64_t(decayStart)+decayLength;
            }
            bool active(int frame) const noexcept { return frame<duration-first || inDecay(frame) || holdZero; }
            float levelAt(int frame) const noexcept
            {
                if(holdZero && frame>=int64_t(decayStart)+decayLength)return 0.f;
                if(decayLength && frame>=decayStart)
                {
                    const float t=std::min(1.f,(float(frame-decayStart)+fraction)/decayLength);
                    return target*(std::exp(-8.f*t)*(1.f-t));
                }
                return duration ? (float(first+frame)+fraction)*target/duration : 0.f;
            }
        };
        ModulationRamp modulationRamp(bool pulseWidth) const noexcept
        {
            if(peak<=0.f)return {};
            const float target=inverted ? -peak : peak;
            if(!pulseWidth || !hasExponentialAD())
            {
                // Pitch and FM only project attacks with a one-frame stride.
                if(phase==Phase::Attack && attackStride()==1)return {counter,attack,target};
                return {};
            }

            // A retrigger can finish the projected sweep before the native
            // one. Keep outputting zero until the held control catches up.
            const double left=pulseRemaining-decay;
            const bool holdZero=(phase==Phase::Attack && left<std::max(0,attack-counter))
                || (phase==Phase::Decay && left< -counter);
            if(pulseRemaining<=0 && !holdZero)return {};

            // Keep the fractional part separate so long sweeps retain precision.
            const int untilPeak=static_cast<int>(std::ceil(left));
            return {attack-std::max(0,untilPeak),attack,target,untilPeak,decay,
                    static_cast<float>(untilPeak-left),holdZero};
        }

        template <typename Segment>
        void render (int frames,Segment&& segment) noexcept
        {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
            if(pulseRemaining>0.0)pulseRemaining=std::max(0.0,pulseRemaining-frames);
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
                    if(releasing){phase=Phase::Idle;level=0;}
                    else
                    {
                        phase=Phase::Sustain;level=sustain;counter=0;
                    }
                }
                else return;
            }
            if(frames>0)segment(phase==Phase::Sustain ? (inverted ? -sustain : sustain) : 0,frames);
        }

    private:
        bool hasExponentialAD() const noexcept
        {
            return !linearDecay && sustain==0.f && release==0;
        }

        double pulseLevelRatio() const noexcept
        {
            if(pulseRemaining>decay)return 1.0-(pulseRemaining-decay)/attack;
            if(pulseRemaining<=0)return 0;
            const double remaining=pulseRemaining/decay;
            return remaining*std::exp(8.0*(remaining-1.0));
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
        Phase phase {Phase::Idle};
        int attack {},decay {},release {},counter {},boundary {},step {};
        float peak {},sustain {},level {},initial {};
        bool inverted {},linearDecay {};
        // Total attack and decay frames left, including the fractional tail.
        double pulseRemaining{};
    };
}
