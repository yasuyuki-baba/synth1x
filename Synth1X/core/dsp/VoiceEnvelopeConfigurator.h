#pragma once
#include "AmplitudeEnvelope.h"
#include "FilterEnvelope.h"
#include "FilterPerformance.h"
#include "ModulationEnvelope.h"
#include <optional>
#include <tuple>

namespace synth1x::dsp
{
    struct AmplitudeEnvelopeSettings
    {
        float attack {},decay {},sustain {},release {},gain {},sensitivity {};
    };
    struct ModulationEnvelopeSettings
    {
        float attackDial {},decayDial {};
        float amountDial {64};
        bool pulseWidth {},fm {};
    };
    struct FilterEnvelopeSettings
    {
        float attack {},decay {},sustain {},release {};
        float cutoffIndex {};
        float tracking {},amount {};
        bool velocity {};
        auto fields() const noexcept
        {
            return std::tie(attack,decay,sustain,release,cutoffIndex,tracking,amount,velocity);
        }
    };
    struct FilterEnvelopeInput
    {
        FilterEnvelopeSettings settings;
        int note,velocityLevel;
        float unisonOffset,sampleRate;
        bool operator==(const FilterEnvelopeInput& other) const noexcept
        {
            return settings.fields()==other.settings.fields() && note==other.note
                && velocityLevel==other.velocityLevel && unisonOffset==other.unisonOffset
                && sampleRate==other.sampleRate;
        }
    };
    struct FilterEnvelopeValues
    {
        float keyboardOffset;
        int attack,decay,release;
        float peak,sustain;
        bool negative;

        void apply(FilterEnvelope& envelope,float& offset) const noexcept
        {
            offset=keyboardOffset;
            envelope.configure(attack,decay,peak,sustain,release,negative);
        }
    };
    struct VoiceEnvelopeConfigurator
    {
        static void amplitude(AmplitudeEnvelope& envelope,float& referenceVelocity,
            const AmplitudeEnvelopeSettings& settings,float level,float sampleRate,bool noteAssignment=false) noexcept
        {
            const float velocity=AmplitudeEnvelope::velocityForDials(
                static_cast<int>(std::lround(level*127.0f)),fractionalDial(settings.sensitivity));
            const float gain=AmplitudeEnvelope::gainForDial(fractionalDial(settings.gain));
            // Sensitivity is sampled at note assignment. Running edits preserve
            // the sounding physical core's velocity reference.
            if(noteAssignment)referenceVelocity=velocity;
            envelope.setGainFactors(gain,referenceVelocity);
            envelope.setParameters(ReleaseRamp::durationFrames(settings.attack,sampleRate),
                ReleaseRamp::durationFrames(settings.decay,sampleRate),
                static_cast<float>(std::clamp(std::isfinite(settings.sustain) ? settings.sustain : 0.0f,0.0f,1.0f)*2048.0f),
                ReleaseRamp::durationFrames(settings.release,sampleRate));
        }
        static void modulation(FilterEnvelope& envelope,const ModulationEnvelopeSettings& settings,float sampleRate) noexcept
        {
            envelope.configure(
                ReleaseRamp::durationFrames(ModulationEnvelope::timeSeconds(settings.attackDial,true),sampleRate),
                ReleaseRamp::durationFrames(ModulationEnvelope::timeSeconds(settings.decayDial,false),sampleRate),
                ModulationEnvelope::peak(settings.amountDial,settings.pulseWidth ? 2 : settings.fm ? 1 : 0),
                0,0,settings.amountDial<64,settings.fm);
        }
        static void filter(FilterEnvelope& envelope,float& keyboardOffset,float unisonOffset,
            const FilterEnvelopeSettings& settings,int note,float level,float sampleRate) noexcept
        {
            const int velocity=settings.velocity
                ? FilterPerformance::velocityLevel(static_cast<int>(std::lround(level*127.0f))) : 0;
            filterValues({settings,note,velocity,unisonOffset,sampleRate}).apply(envelope,keyboardOffset);
        }
        static FilterEnvelopeValues filterValues(const FilterEnvelopeInput& input) noexcept
        {
            const auto& [settings,note,velocityLevel,unisonOffset,sampleRate]=input;
            const float baseIndex=settings.cutoffIndex;
            const float keyboardOffset=FilterPerformance::keyboardOffset(baseIndex,settings.tracking,note);
            const auto depthFor=[&](float coordinate) {
                return settings.velocity ? (static_cast<float>(velocityLevel)*coordinate)*(1.0f/127.0f) : coordinate;
            };
            const float bounded=FilterEnvelope::boundedAmount(baseIndex+keyboardOffset+unisonOffset,depthFor(settings.amount));
            const float amountDial=settings.amount*64.0f+63.0f;
            const float sustainDial=fractionalDial(settings.sustain);
            const auto sustainAtDepth=[&](float depth) {
                return compatibleControlCurve(sustainDial,[&](int value) {
                    // Keep the original normalized source word at exact knots.
                    const float unit=value==sustainDial ? settings.sustain : static_cast<float>(value)/127.0f;
                    return std::trunc(depth*unit);
                });
            };
            const auto levelAtKnot=[&](int cutoff,int dial,bool sustain) {
                const float amount=depthFor((dial-63.0f)/64.0f);
                const float depth=std::abs(FilterEnvelope::boundedAmount(cutoff,amount))*1024.0f;
                return sustain ? sustainAtDepth(depth) : std::trunc(depth);
            };
            const auto response=[&](bool sustain) {
                return compatibleControlCurve(baseIndex,[&](int base) {
                    return compatibleControlCurve(keyboardOffset,[&](int keyboard) {
                        return compatibleControlCurve(unisonOffset,[&](int offset) {
                            return compatibleControlCurve(amountDial,[&](int dial) {
                                return levelAtKnot(base+keyboard+offset,dial,sustain);
                            });
                        });
                    });
                });
            };
            const float peak=response(false),sustain=response(true);
            return {keyboardOffset,ReleaseRamp::durationFrames(settings.attack,sampleRate),
                ReleaseRamp::durationFrames(settings.decay,sampleRate),ReleaseRamp::durationFrames(settings.release,sampleRate),
                peak,sustain,bounded<0};
        }
    };

    struct FilterEnvelopeCache
    {
        void configure(FilterEnvelope& envelope,float& offset,const FilterEnvelopeInput& input) noexcept
        {
            if(!previous || !(*previous==input))
            {
                values=VoiceEnvelopeConfigurator::filterValues(input);
                previous=input;
            }
            values.apply(envelope,offset);
        }

    private:
        std::optional<FilterEnvelopeInput> previous;
        FilterEnvelopeValues values {};
    };
}
