#pragma once
#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <cmath>
#include "DiodeLanes.h"

#if defined(__GNUC__) && !defined(__clang__) && (defined(__aarch64__) || defined(__FMA__))
#pragma GCC push_options
#pragma GCC optimize ("fp-contract=off")
#endif

namespace synth1x::dsp
{
    // CVcf serialized mode4, Win64 RVA0x398b0. Double diode recurrence,
    // zero-stuffed oversampling and an independent high-pass feedback state.
    class DiodeKernel
    {
    public:
        void reset() noexcept { state.fill(0);lastRate=lastIndex=-1; }
        void configure(int rate,double index,float resonance) noexcept
        {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
            index=std::clamp(index,0.0,1023.0);
            if(rate==lastRate && index==lastIndex && resonance==lastResonance)return;
            if(rate!=lastRate || index!=lastIndex)
            {
                oversampling=rate<=48000 ? 2 : 1;
                const float exponent=static_cast<float>(index)*(1.0f/1024.0f);
                const float frequency=static_cast<float>(std::exp(std::log(1066.6666666666667)*static_cast<double>(exponent))*15.0);
                const double cutoff=std::min(static_cast<double>(frequency)*1.5,(static_cast<double>(rate)*.5)*.9);
                const double inverseRate=1.0/static_cast<double>(rate*oversampling);
                const double g=std::tan((cutoff*3.141592653589793)*inverseRate);
                coefficients.a=1.0/(g+1.0);coefficients.G=coefficients.a*g;coefficients.p=coefficients.G*.5;
                const double bBase=1.0/(1.0-coefficients.p*coefficients.p);
                coefficients.b=bBase*coefficients.p;coefficients.c=coefficients.b*coefficients.p;
                const double dBase=1.0/(1.0-coefficients.c);
                coefficients.d=dBase*coefficients.p;coefficients.e=(coefficients.p*2.0)/(1.0-(coefficients.p*2.0)*coefficients.d);
                coefficients.f=coefficients.c*coefficients.d;
                const double hBase=1.0/(1.0-coefficients.d*coefficients.p);
                coefficients.h=(coefficients.p*2.0)*hBase;
                coefficients.ib=bBase*coefficients.a;coefficients.ic=dBase*coefficients.a;coefficients.ia=hBase*coefficients.a;
                double highpass=30.0;
                if(cutoff>=300.0)highpass=120.0;
                else if(cutoff>=100.0)
                {
                    const double lo=std::log(100.0);
                    const double fraction=(std::log(cutoff)-lo)/(std::log(300.0)-lo);
                    highpass=std::exp(fraction*(std::log(120.0)-std::log(30.0))+std::log(30.0));
                }
                const double hpG=std::tan((highpass*3.141592653589793)*inverseRate);
                hpA=1.0/(hpG+1.0);
                coefficients.hpB=(hpG*2.0)*hpA;coefficients.hpNegative=-hpA;
            }
            lastRate=rate;lastIndex=index;lastResonance=resonance;
            coefficients.k=static_cast<double>(resonance)*15.0;
            coefficients.feedback=hpA*coefficients.k;coefficients.denominator=1.0/(1.0+coefficients.feedback*(coefficients.f*coefficients.e));
            scale=static_cast<double>(static_cast<float>(oversampling)*0.6499999761581421f)*(1.0+coefficients.k*0.20000000298023224);
        }
        float process(float input) noexcept
        {
            // Past resonance can leave a high-pass tail after k returns to zero.
            if(coefficients.k==0.0 && std::bit_cast<uint64_t>(state[4])==0 && lastRate>0)
                return processWithoutFeedback(input);
            return processScalar<true>(input);
        }

    private:
#if defined(_MSC_VER)
        __declspec(noinline)
#elif defined(__GNUC__) || defined(__clang__)
        [[gnu::noinline]]
#endif
        float processWithoutFeedback(float input) noexcept { return processScalar<false>(input); }

        template<bool feedbackActive>
        float processScalar(float input) noexcept
        {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
            double output=0;
            for(int sub=0;sub<oversampling;++sub)
                output=step<feedbackActive>(state,coefficients,sub==0 ? static_cast<double>(input) : 0.0,
                    [](double value) {
                        return std::abs(value)>3.0 ? std::copysign(1.0,value) :
                            ((value*value+27.0)*value)/((value*9.0)*value+27.0);
                    });
            return static_cast<float>(output*scale);
        }

    public:
#if SYNTH1X_DIODE_PAIR
        template<class WriteFrame>
        void processPair(DiodeKernel& other,const float* first,const float* second,int frames,WriteFrame writeFrame) noexcept
        {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
            if (oversampling!=other.oversampling)
            {
                for(int frame=0;frame<frames;++frame)
                    writeFrame(frame,process(first[frame]),other.process(second[frame]));
                return;
            }
            const StepCoefficients<DiodeLanes> packed{
                {coefficients.a,other.coefficients.a},
                {coefficients.G,other.coefficients.G},
                {coefficients.p,other.coefficients.p},
                {coefficients.b,other.coefficients.b},
                {coefficients.c,other.coefficients.c},
                {coefficients.d,other.coefficients.d},
                {coefficients.e,other.coefficients.e},
                {coefficients.f,other.coefficients.f},
                {coefficients.h,other.coefficients.h},
                {coefficients.ib,other.coefficients.ib},
                {coefficients.ic,other.coefficients.ic},
                {coefficients.ia,other.coefficients.ia},
                {coefficients.hpB,other.coefficients.hpB},
                {coefficients.hpNegative,other.coefficients.hpNegative},
                {coefficients.k,other.coefficients.k},
                {coefficients.feedback,other.coefficients.feedback},
                {coefficients.denominator,other.coefficients.denominator},
            };
            const DiodeLanes scales(scale,other.scale);
            std::array<DiodeLanes,5> states{{
                {state[0],other.state[0]},{state[1],other.state[1]},{state[2],other.state[2]},
                {state[3],other.state[3]},{state[4],other.state[4]}}};
            for(int frame=0;frame<frames;++frame)
            {
                const DiodeLanes input(first[frame],second[frame]);
                DiodeLanes output=0.0;
                for(int sub=0;sub<oversampling;++sub)
                    output=step(states,packed,sub==0 ? input : DiodeLanes(0.0),[](DiodeLanes value) {
                        // The rational function evaluates to +/-1 at +/-3 exactly.
                        const auto clipped=value.clamped();
                        return ((clipped*clipped+27.0)*clipped)/((clipped*9.0)*clipped+27.0);
                    });
                const auto result=(output*scales).read();
                writeFrame(frame,static_cast<float>(result[0]),static_cast<float>(result[1]));
            }
            for(std::size_t j=0;j<states.size();++j)
            {
                const auto values=states[j].read();
                state[j]=values[0];
                other.state[j]=values[1];
            }
        }
#endif
        const std::array<double,5>& readState() const noexcept {return state;}
    private:
        template<class T>
        struct StepCoefficients
        {
            T a;
            T G;
            T p;
            T b;
            T c;
            T d;
            T e;
            T f;
            T h;
            T ib;
            T ic;
            T ia;
            T hpB;
            T hpNegative;
            T k;
            T feedback;
            T denominator;
        };

        template<bool feedbackActive=true,class T,class Shape>
        static T step(std::array<T,5>& state,const StepCoefficients<T>& coefficients,T input,Shape shape) noexcept
        {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
            const T t4=state[3]*coefficients.a;
            const T t3=state[2]*coefficients.ib+t4*coefficients.b;
            const T t2=state[1]*coefficients.ic+t3*coefficients.d;
            const T t1=state[0]*coefficients.ia+t2*coefficients.h;
            T u=input;
            if constexpr(feedbackActive)
            {
                T sum=t2*coefficients.c+t1*coefficients.f;sum=sum+t3*coefficients.p;sum=sum+t4;
                u=(input-sum*coefficients.feedback-state[4]*coefficients.hpNegative)*coefficients.denominator;
            }
            else
                u=input+0.0;
            const T shaped=shape(u)*1.2857142857142858;
            const T v1=shaped*coefficients.e+t1;
            const T v2=v1*coefficients.d+t2;
            const T v3=v2*coefficients.b+t3;
            const T v4=v3*coefficients.p+t4;
            state[0]=((v2+shaped)-state[0])*coefficients.G+v1;
            state[1]=((v3+v1)*.5-state[1])*coefficients.G+v2;
            state[2]=((v4+v2)*.5-state[2])*coefficients.G+v3;
            state[3]=(v3*.5-state[3])*coefficients.G+v4;
            if constexpr(feedbackActive)
                state[4]=state[4]+(v4*coefficients.k-state[4])*coefficients.hpB;
            return v3;
        }

        std::array<double,5> state{};
        int lastRate{-1},oversampling{1};double lastIndex{-1};float lastResonance{};
        StepCoefficients<double> coefficients{};
        double hpA{},scale{};
    };
}

#if defined(__GNUC__) && !defined(__clang__) && (defined(__aarch64__) || defined(__FMA__))
#pragma GCC pop_options
#endif
