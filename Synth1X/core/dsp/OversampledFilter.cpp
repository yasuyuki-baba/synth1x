#include "Filter.h"

#if defined(SYNTH1X_STEREO_STRICT_FP) && defined(__GNUC__) && !defined(__clang__)
#pragma GCC push_options
#pragma GCC optimize ("fp-contract=off")
#endif

namespace synth1x::dsp
{
    // Use the exact endpoint on the final internal sample, including in SIMD.
    template<class Sample>
    static auto ramp(Sample start,Sample end,int count)
    {
        const Sample step=(end-start)/Sample(float(count));
        return [=](int frame) {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
            return frame+1==count ? end : start+step*Sample(float(frame+1));
        };
    }

    template<class Sample>
    static auto lp24Ramp(Lp24Kernel::Targets<Sample> first,Lp24Kernel::Targets<Sample> last,int count)
    {
        const auto pole=ramp(first.pole,last.pole,count);
        const auto gain=ramp(first.gain,last.gain,count);
        const auto feedback=ramp(first.feedback,last.feedback,count);
        return [=](int i) {return Lp24Kernel::Targets<Sample>{pole(i),gain(i),feedback(i)};};
    }

    void Filter::renderOversampled(float* samples,int factor,Cutoff cutoff) noexcept
    {
        if(offline::bypassFilter())return;
        const float start=beginFrame(cutoff);
        if(mode==Mode::Diode)
        {
            // Keep the nonlinear kernel's coefficient relationships intact.
            const auto index=ramp(start,cutoff.end,factor);
            for(int i=0;i<factor;++i)samples[i]=process(samples[i],index(i));
        }
        else if(mode==Mode::LP24)
        {
            auto& lp=nativeLp24;
            lp.configure(start,resonanceNorm);
            if(start==cutoff.end)
            {
                for(int i=0;i<factor;++i)samples[i]=finishSample(lp.process(samples[i]));
                return;
            }
            const auto first=lp.targets();
            lp.configure(cutoff.end,resonanceNorm);
            const auto targets=lp24Ramp(first,lp.targets(),factor);
            for(int i=0;i<factor;++i)samples[i]=finishSample(lp.processAt(samples[i],targets(i)));
        }
        else
        {
            auto& svf=nativeStateVariable;
            svf.configure(sampleRate,start,resonanceNorm);
            if(start==cutoff.end)
            {
                for(int i=0;i<factor;++i)samples[i]=finishSample(svf.process(samples[i],static_cast<int>(mode)));
                return;
            }
            const float first=svf.getCoefficient();
            svf.configure(sampleRate,cutoff.end,resonanceNorm);
            const auto frequency=ramp(first,svf.getCoefficient(),factor);
            for(int i=0;i<factor;++i)
                samples[i]=finishSample(svf.processAt(samples[i],static_cast<int>(mode),frequency(i)));
        }
    }

#if SYNTH1X_DIODE_PAIR
    void Filter::renderOversampledPair(Filter& other,float* first,float* second,int factor,
                                      Cutoff left,Cutoff right) noexcept
    {
        const float a=beginFrame(left),b=other.beginFrame(right);
        if(a==left.end && b==right.end)
            return renderPairRun(other,first,second,factor,left.end,right.end);
#if SYNTH1X_STEREO_SIMD
        const auto write=[&](int i,float x,float y) {
            first[i]=finishSample(x);
            second[i]=other.finishSample(y);
        };
        if(mode==Mode::LP24)
        {
            auto& x=nativeLp24;
            auto& y=other.nativeLp24;
            x.configure(a,resonanceNorm);
            y.configure(b,other.resonanceNorm);
            const auto start=x.pairedTargets(y);
            x.configure(left.end,resonanceNorm);
            y.configure(right.end,other.resonanceNorm);
            x.processPairAt(y,first,second,factor,write,lp24Ramp(start,x.pairedTargets(y),factor));
            return;
        }
        if(mode!=Mode::Diode)
        {
            auto& x=nativeStateVariable;
            auto& y=other.nativeStateVariable;
            x.configure(sampleRate,a,resonanceNorm);
            y.configure(other.sampleRate,b,other.resonanceNorm);
            const StereoFloat start(x.getCoefficient(),y.getCoefficient());
            x.configure(sampleRate,left.end,resonanceNorm);
            y.configure(other.sampleRate,right.end,other.resonanceNorm);
            const StereoFloat end(x.getCoefficient(),y.getCoefficient());
            x.processPairAt(y,first,second,factor,static_cast<int>(mode),write,ramp(start,end,factor));
            return;
        }
#endif
        const auto x=ramp(a,left.end,factor),y=ramp(b,right.end,factor);
        for(int i=0;i<factor;++i)renderPairRun(other,first+i,second+i,1,x(i),y(i));
    }
#endif
}

#if defined(SYNTH1X_STEREO_STRICT_FP) && defined(__GNUC__) && !defined(__clang__)
#pragma GCC pop_options
#endif
