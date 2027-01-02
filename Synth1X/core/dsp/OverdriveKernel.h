#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include "BiasedOverdriveKernel.h"
#include "StereoFloat.h"
#include "DoublePair.h"
#if defined(SYNTH1X_STEREO_STRICT_FP) && defined(__GNUC__) && !defined(__clang__)
#pragma GCC push_options
#pragma GCC optimize ("fp-contract=off")
#endif

namespace synth1x::dsp
{
    // MultiFX overdrive modes0/1/2: waveshaper0x83d0 and post-filter0x7dc0.
    class OverdriveKernel
    {
        struct Biquad
        {
            float b0=0,b1=0,b2=0,a1=0,a2=0;
            std::array<float,2> x1{},x2{},y1{},y2{};
            float process(float input,int channel) noexcept
            {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
                return step(input,x1[channel],x2[channel],y1[channel],y2[channel],b0,b1,b2,a1,a2);
            }

            template<class Sample>
            static Sample step(Sample input,Sample& x1,Sample& x2,Sample& y1,Sample& y2,
                               Sample b0,Sample b1,Sample b2,Sample a1,Sample a2) noexcept
            {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
                Sample output=x1*b1+input*b0;
                output=output+b2*x2;
                output=output-y1*a1;
                output=output-a2*y2;
                x2=x1;x1=input;y2=y1;y1=output;
                return output;
            }
            void configure(float frequency,float q,int rate,bool highPass) noexcept
            {
                const float omega=static_cast<float>((static_cast<double>(frequency)*6.283185307179586)/rate);
                // The DLL cosine path rounds its double result to float.
                // Direct cosf differs near a dial boundary and excites this Q3 filter.
                const float sine=std::sin(omega),cosine=static_cast<float>(std::cos(static_cast<double>(omega))),alpha=sine/(q*2.0f);
                const float reciprocal=1.0f/(alpha+1.0f);
                float numerator=highPass ? cosine+1.0f : 1.0f-cosine;
                b0=(numerator*.5f)*reciprocal;b1=(highPass ? -numerator : numerator)*reciprocal;b2=b0;
                a1=(cosine*-2.0f)*reciprocal;a2=(1.0f-alpha)*reciprocal;
            }
        };

        // At high internal rates the poles of the 100 Hz high-pass are very
        // close to unity. Keep both the coefficients and history in double.
        struct HighPass
        {
            double b0{},a1{},a2{};
            std::array<double,2> x1{},x2{},y1{},y2{};
            void configure(int rate) noexcept
            {
                const double omega=6.283185307179586*100./rate;
                const double cosine=std::cos(omega),alpha=std::sin(omega)/(2.*2.3);
                const double scale=1./(1.+alpha);
                b0=(1.+cosine)*.5*scale;
                a1=-2.*cosine*scale;
                a2=(1.-alpha)*scale;
            }
            template<class T>
            static T step(T x,T& x1,T& x2,T& y1,T& y2,T b0,T a1,T a2) noexcept
            {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
                // Factor out b0 before applying the two zeros at DC.
                const T y=((x-x1)+(x2-x1))*b0-a1*y1-a2*y2;
                x2=x1;x1=x;y2=y1;y1=y;
                return y;
            }
            float process(float x,int i) noexcept
            {
                return static_cast<float>(step(double(x),x1[i],x2[i],y1[i],y2[i],b0,a1,a2));
            }
        };
        HighPass precise;
        bool highRate=false;
        float finish(float sample,int channel) noexcept
        {
            const float x=filters[0].process(sample,channel);
            return highRate ? precise.process(x,channel) : filters[1].process(x,channel);
        }
    public:
        void prepare(int rate,bool preserve=false,bool oversampled=false) noexcept
        {
            sampleRate=rate;highRate=oversampled;
            if(!preserve){filters={};precise={};silentFrames=0;}
            if(highRate)precise.configure(rate);
            else filters[1].configure(100.0f,2.3f,sampleRate,true);
            overdriveOne.prepare(rate,preserve);configureFilters();
        }
        void setDials(float first,float second,float third) noexcept
        {
            if(first!=previous[0])
            {
                drive=static_cast<float>(std::pow(10.0,((first*(1.0/127.0))*70.0-10.0)*.05));
                const float v=(drive+1.0f)*(drive+1.0f)*drive+1.0f;
                normalization=1.0f/(-1.0f/v+1.0f);
                normalizationOne=2.0f/BiasedOverdriveKernel::shape(drive);
            }
            if(second!=previous[1]){tone=second;configureFilters();}
            level=static_cast<float>(third+2)*(1.0f/129.0f);previous={first,second,third};
        }
        bool process(int type,float* left,float* right,int count,bool silent) noexcept
        {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
            if(silent)
            {
                if(silentFrames>static_cast<int>(sampleRate*.025f))return true;
                silentFrames+=count;
            }
            else silentFrames=0;
#if SYNTH1X_STEREO_SIMD
            if(right && right!=left)
            {
                if(type==0)processStereo<0>(left,right,count,silent);
                else if(type==1)processStereo<1>(left,right,count,silent);
                else processStereo<2>(left,right,count,silent);
                return false;
            }
#endif
            const float gain=level*normalization;
            const auto shape=[&](float input){
                if(type==1)
                {
                    const float value=(input+.0001f)*drive,absolute=std::abs(value);
                    return std::copysign(analogMagnitude(absolute,gain),value);
                }
                return foldDigital(drive*input)*gain;
            };
            for(int i=0;i<count;++i)
            {
                const float l=silent ? 0.0f : left[i];
                const float shapedLeft=type==0 ? overdriveOne.process(l*drive,0)*(level*normalizationOne) : shape(l);
                left[i]=finish(shapedLeft,0);
                if(right)
                {
                    const float r=silent ? 0.0f : right[i];
                    const float shapedRight=type==0 ? overdriveOne.process(r*drive,1)*(level*normalizationOne) : shape(r);
                    right[i]=finish(shapedRight,1);
                }
            }
            return false;
        }
        static float foldDigital(float value) noexcept
        {
            if(std::abs(value)<=.7f)return value;
            constexpr float period=.7f*4.f;
            const float distance=std::abs(value-.7f);
            float remainder;
            // Below 2^24 the cycle count uses at most 23 bits. Its product with
            // the Float32 period is exact in double, including at fold boundaries.
            if(distance<0x1p24f)
            {
                const int cycles=static_cast<int>(static_cast<double>(distance)/period);
                remainder=static_cast<float>(distance-static_cast<double>(cycles)*period);
            }
            else remainder=std::fmod(distance,period);
            return std::abs(remainder-.7f*2.f)-.7f;
        }

    private:
        template<class Sample>
        static Sample analogMagnitude(Sample magnitude,Sample gain) noexcept
        {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
            const Sample one=1.0f;
            Sample denominator=magnitude+one;
            denominator=denominator*denominator;
            denominator=denominator*magnitude;
            denominator=denominator+one;
            return (Sample(-1.0f)/denominator+one)*gain;
        }

#if SYNTH1X_STEREO_SIMD
        struct StereoBiquad
        {
            Biquad& state;
            StereoFloat x1,x2,y1,y2,b0,b1,b2,a1,a2;
            explicit StereoBiquad(Biquad& filter)
                :state(filter),x1(filter.x1[0],filter.x1[1]),x2(filter.x2[0],filter.x2[1]),
                 y1(filter.y1[0],filter.y1[1]),y2(filter.y2[0],filter.y2[1]),
                 b0(filter.b0),b1(filter.b1),b2(filter.b2),a1(filter.a1),a2(filter.a2) {}
            StereoFloat process(StereoFloat input)
            {
                return Biquad::step(input,x1,x2,y1,y2,b0,b1,b2,a1,a2);
            }
            void save() const
            {
                state.x1=x1.read();state.x2=x2.read();state.y1=y1.read();state.y2=y2.read();
            }
        };

        struct StereoHighPass
        {
            HighPass& state;
            DoublePair x1,x2,y1,y2,b0,a1,a2;
            explicit StereoHighPass(HighPass& filter)
                :state(filter),x1(filter.x1[0],filter.x1[1]),x2(filter.x2[0],filter.x2[1]),
                 y1(filter.y1[0],filter.y1[1]),y2(filter.y2[0],filter.y2[1]),
                 b0(filter.b0),a1(filter.a1),a2(filter.a2) {}
            StereoFloat process(StereoFloat input)
            {
                const auto samples=input.read();
                const auto output=HighPass::step(DoublePair(samples[0],samples[1]),x1,x2,y1,y2,b0,a1,a2).read();
                return StereoFloat(static_cast<float>(output[0]),static_cast<float>(output[1]));
            }
            void save() const
            {
                state.x1=x1.read();state.x2=x2.read();state.y1=y1.read();state.y2=y2.read();
            }
        };

        template<int type>
        void processStereo(float* left,float* right,int count,bool silent) noexcept
        {
            if(highRate)processStereoBlock<type>(left,right,count,silent,StereoHighPass(precise));
            else processStereoBlock<type>(left,right,count,silent,StereoBiquad(filters[1]));
        }

        template<int type,class Filter>
        void processStereoBlock(float* left,float* right,int count,bool silent,Filter high) noexcept
        {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
            StereoBiquad low(filters[0]);
            const StereoFloat drivePair(drive),gainPair(level*normalization);
            auto state=overdriveOne.stereoState();
            const float biasedGain=level*normalizationOne;
            for(int i=0;i<count;++i)
            {
                const float l=silent ? 0.0f : left[i],r=silent ? 0.0f : right[i];
                StereoFloat shaped;
                if constexpr(type==0)
                {
                    shaped=overdriveOne.process(StereoFloat(l,r)*drivePair,state)*biasedGain;
                }
                else if constexpr(type==1)
                {
                    const auto value=(StereoFloat(l,r)+0.0001f)*drivePair;
                    shaped=analogMagnitude(value.absolute(),gainPair).copySign(value);
                }
                else shaped=StereoFloat(foldDigital(l*drive),foldDigital(r*drive))*gainPair;
                const auto output=high.process(low.process(shaped)).read();
                left[i]=output[0];
                right[i]=output[1];
            }
            if constexpr(type==0)overdriveOne.saveStereoState(state);
            low.save();high.save();
        }
#endif

        void configureFilters() noexcept
        {
            const float frequency=static_cast<float>(std::exp(std::log(40.0)*(tone*(1.0/127.0)))*400.0);
            // Keep the resonant low-pass below Nyquist, including at 32 kHz.
            filters[0].configure(std::min(frequency,0.49f*sampleRate),3.0f,sampleRate,false);
        }
        int sampleRate=44100,silentFrames=0;float tone=64;
        float drive=1,normalization=1,normalizationOne=1,level=1;
        BiasedOverdriveKernel overdriveOne;
        std::array<float,3> previous{-1,-1,-1};std::array<Biquad,2> filters{};
    };
}

#if defined(SYNTH1X_STEREO_STRICT_FP) && defined(__GNUC__) && !defined(__clang__)
#pragma GCC pop_options
#endif
