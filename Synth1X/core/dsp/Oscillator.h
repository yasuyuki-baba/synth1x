#pragma once

#include <cstdint>
#include <cmath>
#include <algorithm>
#include "FractionalDial.h"
#include "NoiseGenerator.h"
#include "ModulationEnvelope.h"
#include "PulseWidthRead.h"
#include "WaveTableBank.h"
#include "WaveTableRead.h"

namespace synth1x::dsp {

    static constexpr uint32_t kPhaseBits27 = 27;
    static constexpr uint32_t kPhaseMask27 = 0x07ffffff;
    static constexpr uint32_t kPhaseScale27 = (1u << kPhaseBits27);

    // Native frequency and phase words are discrete compatibility boundaries.
    // Audio samples and interpolation use Float32 throughout the graph.
    inline uint32_t compatiblePhaseIncrement(float frequency,float sampleRate) noexcept
    {
        const float increment=(frequency/sampleRate)*static_cast<float>(kPhaseScale27);
        return static_cast<uint32_t>(static_cast<float>(increment))&kPhaseMask27;
    }

    class Oscillator {
    public:
        Oscillator() { reset(); }
        void setSampleRate(float sr) {
            if(sampleRate!=sr)
            {
                incrementReady=false;
                cachedBank=nullptr;
            }
            sampleRate=sr;
        }

        uint32_t getPhaseFixed27() const noexcept { return phaseAcc32; }
        void setPhaseFixed27(uint32_t p) noexcept { phaseAcc32 = p & kPhaseMask27; }
        uint32_t getPhaseIncFixed27() const noexcept { return phaseIncFixed27; }
        void synchronizeNoise(uint32_t master,uint32_t nextMaster) noexcept { noise.synchronize(master,nextMaster); }

        float readSample(int waveIndex,float pulseWidth,uint32_t phaseOffset27=0,
            const WaveTableBank* bank=nullptr,float nativePulseWidthBins=-1) noexcept
        {
            return prepareRead(waveIndex,pulseWidth,bank,nativePulseWidthBins)
                .at(phaseAcc32+phaseOffset27);
        }

        // The native read stays fixed while audible PWM can vary within a frame.
        struct WaveRead {
            const float* table {};
            float held {};
            uint32_t pulseOffset {};
            float pulseFraction {};

            PulseWidthRead::Coordinate widthCoordinate() const noexcept {
                return {pulseOffset/WaveTableRead::phaseStep,pulseFraction};
            }

        private:
            // Whole-bin offsets preserve the interpolation fraction, even
            // across a table wrap. The FM drive keeps the original width.
            template<unsigned bits,bool moving=false>
            float sampleWave(const float* wave,uint32_t phase,PulseWidthRead::Coordinate width,
                             float* drive=nullptr) const noexcept
            {
                constexpr auto mask=WaveTableRead::indexMask<bits>;
                constexpr auto step=WaveTableRead::phaseStep>>bits;
                const auto base=WaveTableRead::index<bits>(phase);
                const float t=static_cast<float>(phase&(step-1))*(1.f/step);
                const auto saw=[&](uint32_t offset) {
                    const auto i=(base+offset)&mask;
                    const float a=wave[i];
                    return a+(wave[(i+1)&mask]-a)*t;
                };
                const float origin=saw(0);
                const auto original=[&](uint32_t bin){return saw(bin<<bits);};
                if constexpr(!moving)
                    return pulseOffset ? width.fromSaw<true>(origin,original) : origin;
                if(drive)*drive=widthCoordinate().fromSaw<true>(origin,original);
                return width.onGrid<bits>().template fromSaw<true,false>(origin,saw);
            }

        public:
            float pulseAt(const float* fine,uint32_t phase,PulseWidthRead::Coordinate width,
                          float* drive=nullptr) const noexcept
            {
                return fine ? sampleWave<WaveTableBank::fineBits,true>(fine,phase,width,drive)
                            : sampleWave<0,true>(table,phase,width,drive);
            }

            float at(uint32_t phase) const noexcept {
                return table ? sampleWave<0>(table,phase,widthCoordinate()) : held;
            }

            const float* fineTable(const WaveTableBank* bank,int wave) const noexcept {
                if(!bank || !table)return nullptr;
                return bank->fineTableFor(pulseOffset ? 5 : wave,table);
            }

            float fineAt(const float* fine,uint32_t phase) const noexcept {
                return fine ? sampleWave<WaveTableBank::fineBits>(fine,phase,widthCoordinate()) : at(phase);
            }
        };

        WaveRead prepareRead(int waveIndex,float pulseWidth,const WaveTableBank* bank,
                             float nativePulseWidthBins) noexcept
        {
            if(waveIndex==4)return {nullptr,noise.sample()};
            if(!bank)return {};
            const auto revision=bank->tableRevision();
            if(bank!=cachedBank || waveIndex!=cachedWave || revision!=cachedRevision)
            {
                cachedBank=bank;
                cachedWave=waveIndex;
                cachedRevision=revision;
                cachedPulse=waveIndex==1 && bank->hasShape(5);
                if(cachedPulse || waveIndex==0 || waveIndex==2)
                    cachedTable=bank->getNativeTableFor(cachedPulse ? 5 : waveIndex,frequencyHz,&cachedBand).first;
                else
                {
                    cachedBand={};
                    const float frequency=phaseIncFixed27*sampleRate/kPhaseScale27;
                    cachedTable=bank->getTableFor(waveIndex,frequency).first;
                }
            }
            if(cachedPulse)
            {
                const auto width=PulseWidthRead::prepare(nativePulseWidthBins>=0 ? nativePulseWidthBins
                    : ModulationEnvelope::pulseWidthForDial(fractionalDial(pulseWidth),0.0f));
                return {cachedTable,0.0f,width.low*WaveTableRead::phaseStep,width.fraction};
            }
            return {cachedTable};
        }

        // Capture the phase and increment once for a fixed-pitch run.
        auto phaseRun() const noexcept {
            return [start=phaseAcc32,step=phaseIncFixed27](uint32_t i) {return start+i*step;};
        }

        void advancePhase(uint32_t offset=0) noexcept {
            setPhaseFixed27(phaseAcc32+phaseIncFixed27+offset);
        }

        void updatePhaseIncrement(float freqHz) noexcept {
            if(incrementReady && frequencyHz==freqHz)return;
            if(!cachedBand.contains(freqHz))cachedBank=nullptr;
            frequencyHz = freqHz;
            phaseIncFixed27=compatiblePhaseIncrement(freqHz,sampleRate);
            if (phaseIncFixed27 == 0) phaseIncFixed27 = 1;
            incrementReady=true;
        }

        void reset() noexcept { phaseAcc32 = 0; noise.reset(); cachedBank=nullptr; }
        void resetPhase(float phase01) noexcept {
            const float v = (float)phase01 * (float)kPhaseScale27;
            phaseAcc32 = (uint32_t)std::floor(v) & kPhaseMask27;
        }

    private:
        uint32_t phaseAcc32{0}, phaseIncFixed27{1};
        NoiseGenerator noise;
        float sampleRate{44100.0f};
        float frequencyHz{440.0f};
        bool incrementReady{};
        const WaveTableBank* cachedBank {};
        const float* cachedTable {};
        uint64_t cachedRevision {};
        WaveTableBank::FrequencyBand cachedBand {};
        int cachedWave {};
        bool cachedPulse {};
    };

}
