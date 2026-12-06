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

        float renderSample(int waveIndex,float pulseWidth,uint32_t phaseOffset27=0,
            const WaveTableBank* bank=nullptr,float nativePulseWidthBins=-1) noexcept
        {return readSample(waveIndex,pulseWidth,phaseOffset27,bank,nativePulseWidthBins);}

        float readSample(int waveIndex,float pulseWidth,uint32_t phaseOffset27=0,
            const WaveTableBank* bank=nullptr,float nativePulseWidthBins=-1) noexcept
        {
            return prepareRead(waveIndex,pulseWidth,bank,nativePulseWidthBins)
                .at(phaseAcc32+phaseOffset27);
        }

        // The waveform and pulse width stay fixed throughout a host frame.
        struct WaveRead {
            const float* table {};
            float held {};
            uint32_t pulseOffset {};
            float pulseFraction {};

            PulseWidthRead::Coordinate widthCoordinate() const noexcept {
                return {pulseOffset/WaveTableRead::phaseStep,pulseFraction};
            }

            float at(uint32_t phase) const noexcept {
                if(!table)return held;
                return sampleWave(phase,[&](uint32_t p){return WaveTableRead::linear(table,p);});
            }

            const float* fineTable(const WaveTableBank* bank,int wave) const noexcept {
                if(!bank || (wave!=0 && wave!=1))return nullptr;
                return bank->fineTableFor(pulseOffset ? 5 : wave,table);
            }

            float fineAt(const float* fine,uint32_t phase) const noexcept {
                if(!fine)return at(phase);
                return sampleWave(phase,[&](uint32_t p) {
                    constexpr unsigned shift=16-WaveTableBank::fineBits;
                    constexpr unsigned mask=2048*WaveTableBank::fineDensity-1;
                    const auto i=(p>>shift)&mask;
                    const float fraction=float(p&((1u<<shift)-1)) / (1u<<shift);
                    return fine[i]+(fine[(i+1)&mask]-fine[i])*fraction;
                });
            }

            template<class Read> float sampleWave(uint32_t phase,Read read) const noexcept {
                const float origin=read(phase);
                if(!pulseOffset)return origin;
                const float first=.5f*(origin-read(phase+pulseOffset));
                // An integral pulse width selects the first endpoint. Keep the
                // original zero calculation to preserve its floating-point sign.
                if(pulseFraction==0.0f && first!=0.0f)return first;
                const float second=.5f*(origin-read(phase+pulseOffset+WaveTableRead::phaseStep));
                return first+(second-first)*pulseFraction;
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
                    cachedTable=bank->getNativeTableFor(cachedPulse ? 5 : waveIndex,frequencyHz).first;
                else
                {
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

        void advancePhase() noexcept {
            uint32_t next = phaseAcc32 + phaseIncFixed27;
            phaseAcc32 = next & kPhaseMask27;
        }

        void advancePhaseFixedWithOffset(uint32_t offset) noexcept {
            uint32_t next = (phaseAcc32 + phaseIncFixed27 + offset);
            phaseAcc32 = next & kPhaseMask27;
        }

        void updatePhaseIncrement(float freqHz) noexcept {
            if(incrementReady && frequencyHz==freqHz)return;
            cachedBank=nullptr;
            frequencyHz = freqHz;
            phaseIncFixed27=compatiblePhaseIncrement(freqHz,sampleRate);
            if (phaseIncFixed27 == 0) phaseIncFixed27 = 1;
            incrementReady=true;
        }

        void reset() noexcept { phaseAcc32 = 0; noise.reset(); cachedBank=nullptr; }
        void resetPhase(float phase01, int waveIndex) noexcept {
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
        int cachedWave {};
        bool cachedPulse {};
    };

}
