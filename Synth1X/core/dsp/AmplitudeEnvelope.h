#pragma once

#include "ReleaseRamp.h"
#include "EnvelopeCurve.h"
#include "CompatibleControlCurve.h"
#include "FractionalDial.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace synth1x::dsp
{
    // Win64 amplitude control: CEnvelopedObject (0xccc0) and CVca (0x37c30).
    // Gain is normalized to a peak of one, with optional target scale and fractional modulation.
    class AmplitudeEnvelope
    {
    public:
        explicit AmplitudeEnvelope (bool useVectorRamp = false) noexcept : vectorRamp (useVectorRamp) {}
        enum class Phase { Idle, Attack, Decay, Sustain, Release };
        static float gainForDial(int dial) noexcept
        {
            dial=std::clamp(dial,0,127);
            if(dial==0)return 0;
            const float exponent=std::pow(static_cast<float>(dial)*(1.0f/127.0f),0.3f);
            return static_cast<float>(std::exp(std::log(2048.0f)*exponent)*(1.0f/2048.0f));
        }
        static float velocityForDials(int velocity,int sensitivity) noexcept
        {
            velocity=std::clamp(velocity,0,127);sensitivity=std::clamp(sensitivity,0,127);
            const float amount=(static_cast<float>(sensitivity)*(1.0f/127.0f))*(-30.0f);
            float exponent=static_cast<float>(amount)*static_cast<float>(127-velocity);
            exponent*=1.0f/127.0f;exponent*=0.05f;
            return static_cast<float>(std::exp(std::log(10.0f)*exponent));
        }

        static float gainForDial(float dial) noexcept
        {return interpolateDial(dial,[](int value){return gainForDial(value);});}
        static float velocityForDials(int velocity,float sensitivity) noexcept
        {return interpolateDial(sensitivity,[&](int value){return velocityForDials(velocity,value);});}

        void setParameters (int attackFrames,int decayFrames,float sustainLevel,int releaseFrames) noexcept
        {
            attackFrames = std::max (0,attackFrames);
            decayFrames = std::max (0,decayFrames);
            if (phase == Phase::Attack && attack != attackFrames)
                counter = attack > 0 ? static_cast<int> (static_cast<int64_t>(counter)*attackFrames/attack) : 0;
            if (phase == Phase::Decay && decay != decayFrames)
                counter = decay > 0 ? static_cast<int> (static_cast<int64_t>(counter)*decayFrames/decay) : 0;
            attack = attackFrames; decay = decayFrames;
            sustain = std::clamp (sustainLevel,0.0f,2048.0f);
            releaseFrames = std::max (0,releaseFrames);
            releaseDuration = releaseFrames;
            release.setDuration (releaseFrames);
            if (phase == Phase::Sustain) level = sustain;
        }

        void reset() noexcept
        {
            phase = Phase::Idle; level = counter = boundary = 0;
            projectedGain=0.f;
            currentGain = targetGain = 0; rampRemaining=0; lastLevel = lastClockLevel = -1; release.reset();
        }
        bool isActive() const noexcept { return phase != Phase::Idle; }
        Phase getPhase() const noexcept { return phase; }
        float getLevel() const noexcept { return level; }
        int getCounter() const noexcept { return phase == Phase::Release ? release.getCounter() : counter; }
        float getCurrentLevel() const noexcept { return static_cast<float>(level)/2048.0f; }
        // Offline diagnostics; callers serialize with rendering.
        std::array<float,3> readGainState() const noexcept { return {currentGain,targetGain,gainScale}; }
        float getCachedLevel() const noexcept { return lastLevel; }
        bool wasSilent() const noexcept { return silent; }
        bool shouldAdvanceEffectClock() const noexcept { return advanceEffectClock; }

        // CVca applies the two native factors before normalizing its target.
        // Keep their product order while retaining Float32 signal precision.
        void setGainFactors(float first,float second) noexcept
        {
            first=std::isfinite(first) ? std::max(0.0f,first) : 0.0f;
            second=std::isfinite(second) ? std::max(0.0f,second) : 0.0f;
            if(first!=gainFirst || second!=gainScale){gainFirst=first;gainScale=second;lastLevel=lastClockLevel=-1;}
        }

        void setModulation (float first,float second,std::array<bool,2> sineMute={}) noexcept
        {
            const std::array<float,2> clockControls {sineMute[0] ? 2048.0f : first,sineMute[1] ? 2048.0f : second};
            if(clockControls!=lastClockControls)lastClockLevel=-1;
            lastClockControls=clockControls;
            clockMuted=sineMute[0] || sineMute[1];
            // A reduced random-LFO depth retains its old target. Native CLFO
            // queries can then be negative; CVca consumes that signed value.
            if (first!=modulation1 || second!=modulation2)
            {
                modulation1=first;modulation2=second;lastLevel=-1;
            }
        }

        void noteOn() noexcept
        {
            phase = Phase::Attack;
            // Restart position is discrete compatibility metadata. Keep its
            // whole-level anchor separate from the real audio level/gain.
            const float restartLevel = std::trunc(level);
            counter = static_cast<int> (static_cast<float>(attack)*restartLevel/2048);
            release.reset();
        }
        void noteOff() noexcept
        {
            if (phase == Phase::Idle || phase == Phase::Release) return;
            release.start (releaseDuration,level);
            phase = Phase::Release;
        }

        // Optional, span-local reconstruction of the physical VCA gain.
        // The existing segment sequence owns all envelope, mute and clock state.
        struct Projection
        {
            float* increments {};
            int factor {1};
            std::array<const float*,2> endpoints {};
            int position {};

            bool hasLfo() const noexcept { return endpoints[0] || endpoints[1]; }
            float scale(int index) const noexcept
            {
                const float first=endpoints[0] ? endpoints[0][index] : 0.f;
                const float second=endpoints[1] ? endpoints[1][index] : 0.f;
                return attenuation(first,second);
            }
        };

        // An explicit gain horizon may outlive this buffer. Envelope stage
        // timing remains separate from the pending sustain-gain interpolation.
        // Storage must describe its real alignment: the native SSE ramp uses
        // four independent additions, with a scalar alignment prefix and tail.
        void render (float* gains,int frames,int gainHorizon = 0,Projection* projection=nullptr) noexcept
        {
            silent=true;
            advanceEffectClock=false;
            // The native envelope's zero-duration release exit keeps its
            // non-silent dispatch flag, even though it invokes no CVca segment.
            if (phase == Phase::Release && releaseDuration == 0)
            {
                silent = false;
                advanceEffectClock = true;
            }
            // Keep the gain before LFO attenuation across block boundaries.
            // A live level edit can change the target without moving the envelope.
            if(!projection || !projection->hasLfo())projectedGain=-1.f;
            else if(projectedGain<0.f)projectedGain=gainAtLevel(level);
            int offset = 0;
            const auto emit=[&](int count,float target,int horizon=0) {
                const float start=currentGain;
                const bool settledMute=clockMuted && lastLevel==target && rampRemaining==0 && targetGain==0.f;
                segment(gains+offset,count,target,horizon);
                if(projection)
                    project(*projection,gains+offset,count,horizon,start,target,settledMute);
                offset+=count;
            };
            if (phase == Phase::Release)
            {
                release.advance (frames,[&] (float target,int count)
                {
                    emit(count,target,release.segmentHorizon());
                },gainHorizon);
                level = release.getLevel();
                if (!release.isActive()) { phase = Phase::Idle; counter = release.getCounter(); currentGain = 0; }
            }
            while (offset < frames && phase != Phase::Release)
            {
                const int available = frames-offset;
                if (phase == Phase::Attack)
                {
                    if (counter < attack)
                    {
                        const int count = std::min (available,attack-counter);
                        level = static_cast<float>(counter+count)*2048.0f/attack;
                        emit(count,level);
                        counter += count;
                    }
                    if (counter >= attack)
                    {
                        phase = Phase::Decay; level = 2048; counter = boundary = 0;
                        advanceAmplitudeResolution(decay, boundary, step);
                        if (decay == 0 || level <= sustain) { phase = Phase::Sustain; level = sustain; }
                    }
                }
                else if (phase == Phase::Decay)
                {
                    while (offset < frames && counter < decay && level > sustain)
                    {
                        const int count = std::min ({frames-offset,step,decay-counter});
                        level = compatibleControlCurve(2048-sustain,[&](int range) {
                            return exponentialEnvelopeKnot(range,decay-counter-count,decay);
                        })+sustain;
                        emit(count,level);
                        counter += count;
                        if (counter >= boundary) advanceAmplitudeResolution(decay, boundary, step);
                    }
                    if (counter >= decay || level <= sustain)
                    {
                        phase = Phase::Sustain; level = sustain; counter = 0;
                    }
                }
                else
                {
                    if (phase == Phase::Sustain) emit(available,sustain,gainHorizon);
                    else break;
                }
            }
            if (offset < frames)
            {
                std::fill_n(gains+offset,frames-offset,0.f);
                if(projection)
                {
                    std::fill_n(projection->increments+projection->position,frames-offset,0.f);
                    projection->position+=frames-offset;
                    projectedGain=0.f;
                }
            }
        }

    private:
        static float attenuation(float first,float second) noexcept
        {
            return (2048.f-first)*(2048.f-second)*(1.f/4194304.f);
        }

        float gainAtLevel(float target) const noexcept
        {
            return target*gainFirst*gainScale*(1.f/2048.f);
        }

        void project(Projection& p,float* gains,int count,int horizon,float start,float target,bool settledMute) noexcept
        {
            const bool modulated=p.hasLfo();
            const float from=modulated ? projectedGain : start;
            const float to=modulated ? gainAtLevel(target)*attenuation(
                p.endpoints[0] ? 0.f : modulation1,p.endpoints[1] ? 0.f : modulation2) : targetGain;
            const int duration=horizon>0 ? horizon : count;
            const float delta=(to-from)/duration;
            const float inverse=1.f/p.factor;
            const float half=.5f*(1.f-inverse);
            for(int i=0;i<count;++i)
            {
                const int frame=p.position+i;
                // Center the ramp on the host frame and stop at its target.
                const float center=modulated ? (i+1==duration ? to : from+(i+1)*delta) : gains[i];
                const float slope=i+1<duration ? delta : 0.f;
                float first=center-half*slope;
                float step=slope*inverse;
                if(modulated)
                {
                    // The start endpoint is one internal step before the first sample.
                    const float before=(first-step)*p.scale(2*frame);
                    step=((center+half*slope)*p.scale(2*frame+1)-before)*inverse;
                    first=before+step;
                }
                // A held zero can straddle a waveform reset. Only an actual
                // mute may cover the new cycle. Leave the wet clock untouched.
                if(settledMute || center==0.f)step=first=0.f;
                if(silent && (first!=0.f || step!=0.f))silent=false;
                gains[i]=first;
                p.increments[frame]=step;
            }
            p.position+=count;
            if(modulated)projectedGain=count==duration ? to : from+count*delta;
        }

        void segment (float* output,int count,float target,int horizon = 0) noexcept
        {
            if (count <= 0) return;
            // A held full-attenuation knot gates the effect only after the
            // first VCA ramp completes, even when a caller splits that ramp.
            bool heldMute=false;
            if(clockMuted)
            {
                if(target!=lastClockLevel)clockMuteRampRemaining=horizon>0 ? horizon : count;
                heldMute=clockMuteRampRemaining==0;
                clockMuteRampRemaining=std::max(0,clockMuteRampRemaining-count);
            }
            lastClockLevel=target;
            if (lastLevel == target && rampRemaining==0)
            {
                if(targetGain!=0.0f)
                {
                    silent=false;
                    if(!heldMute)observeEffectClock(target);
                }
                std::fill_n (output,count,targetGain);
                return;
            }
            // CVca returns non-silent for every changed-control dispatch,
            // even when its new gain and every rendered sample are zero.
            silent=false;
            if(!heldMute)observeEffectClock(target);
            if(lastLevel!=target)startRamp(target,horizon>0 ? horizon : count);
            renderRamp(output,count);
            lastLevel=target;
        }

        void startRamp(float target,int frames) noexcept
        {
            targetGain=gainAtLevel(target);
            if(modulation1!=0 || modulation2!=0)
                targetGain*=attenuation(modulation1,modulation2);
            rampRemaining=frames;
            rampDelta=(targetGain-currentGain)/static_cast<float>(rampRemaining);
        }

        void renderRamp(float* output,int count) noexcept
        {
            const int total=count;
            count=std::min(count,rampRemaining);
            const float delta=rampDelta;
            int i = 0;
            if (vectorRamp && count >= 7)
            {
                while ((reinterpret_cast<uintptr_t>(output+i)&15u) != 0)
                {
                    currentGain += delta;
                    output[i++] = currentGain;
                }
                float lane3 = currentGain;
                float lane2 = lane3-delta;
                float lane1 = lane2-delta;
                float lane0 = lane1-delta;
                const float four = delta*4.0f;
                for (; i < count-3; i += 4)
                {
                    lane0 += four; lane1 += four; lane2 += four; lane3 += four;
                    output[i] = lane0; output[i+1] = lane1; output[i+2] = lane2; output[i+3] = lane3;
                }
                currentGain = lane3;
            }
            for (; i < count; ++i) { currentGain += delta; output[i] = currentGain; }
            rampRemaining-=count;
            std::fill(output+count,output+total,targetGain);
        }

        void observeEffectClock(float target) noexcept
        {
            // CVca's repeated zero Attack target pauses the downstream
            // effect clocks. Keep this dispatch separate from the audio gain.
            const bool unchangedZeroAttack=phase==Phase::Attack && target<1.0f
                && lastLevel>=0.0f && lastLevel<1.0f && modulation1==0.0f && modulation2==0.0f;
            advanceEffectClock = advanceEffectClock || !unchangedZeroAttack;
        }

        int rampRemaining {};
        float rampDelta {};
        bool vectorRamp {};
        bool silent {true};
        bool advanceEffectClock {};
        bool clockMuted {};
        int clockMuteRampRemaining {};
        std::array<float,2> lastClockControls {};
        float lastClockLevel {-1};
        ReleaseRamp release;
        Phase phase {Phase::Idle};
        int attack {},decay {},releaseDuration {};
        int counter {},boundary {},step {1};
        float sustain {2048},level {},lastLevel {-1};
        float currentGain {},targetGain {};
        float projectedGain {};
        float gainScale {1.0f},gainFirst {1.0f};
        float modulation1 {},modulation2 {};
    };
}
