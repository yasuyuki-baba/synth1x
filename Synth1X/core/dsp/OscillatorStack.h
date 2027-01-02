#pragma once
#include "CompatibleControlCurve.h"
#include "WaveTableRead.h"
#include "PulseWidthRead.h"
#include <algorithm>
#include <array>
#include <cmath>

namespace synth1x::dsp
{
    struct OscillatorStack
    {
        template<unsigned extraBits=0>
        static float read(const float* table,uint32_t phase) noexcept
        {
            return table[tableIndex<extraBits>(phase)];
        }

        template<unsigned extraBits=0>
        static float readPulse(const float* table,uint32_t phase,PulseWidthRead::Coordinate width) noexcept
        {
            const auto index=tableIndex<extraBits>(phase);
            const float origin=table[index];
            return width.onGrid<extraBits>().template fromSaw<false>(origin,[&](uint32_t offset) {
                return table[(index+offset)&WaveTableRead::indexMask<extraBits>];
            });
        }

        static float depth(float dial) noexcept
        {return compatibleControlCurve(std::clamp(dial,0.0f,127.0f),[](int value){return depthKnot(value);});}
        static std::array<float,8> frequencies(float base,float dial) noexcept
        {
            dial=std::clamp(dial,0.0f,127.0f);
            const int low=static_cast<int>(dial);
            auto result=frequencyKnot(base,low);
            if(dial==low)return result;
            const auto next=frequencyKnot(base,low+1);
            for(size_t i=0;i<result.size();++i)result[i]+=(next[i]-result[i])*(dial-low);
            return result;
        }
    private:
        // Stack truncates native coordinates and rounds fine coordinates to the nearest bin.
        template<unsigned extraBits>
        static uint32_t tableIndex(uint32_t phase) noexcept
        {
            if constexpr(extraBits==0)return WaveTableRead::index(phase);
            else return WaveTableRead::nearestIndex<extraBits>(phase);
        }

        // Compatible tuning knots are source coordinates, not audio storage.
        static float depthKnot(int dial) noexcept
        {return static_cast<float>(dial)*(1.0f/127.0f)*20.0f;}
        static std::array<float,8> frequencyKnot(float base,int dial) noexcept
        {
            std::array<float,8> result{};
            const float spacing=depthKnot(dial),logTwo=std::log(2.0f);
            for(int pair=0;pair<4;++pair)
            {
                const float cents=static_cast<float>(pair*2+1)*spacing;
                const float up=std::exp((cents*(1.0f/1200.0f))*logTwo);
                const float down=std::exp((cents*(-1.0f/1200.0f))*logTwo);
                result[pair*2]=up*base;
                result[pair*2+1]=down*base;
            }
            return result;
        }
    };
}
