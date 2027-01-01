#pragma once
#include <algorithm>
#include <cmath>
#include <complex>
#include <numbers>

namespace synth1x::editor
{
// Nominal cutoff and the envelope's signed excursion, before note tracking,
// velocity, unison and LFO offsets. Interpolate the bounded dial knots.
struct FilterSweep
{
    float base,peak;

    FilterSweep(float cutoff,float depth)
    {
        const auto index=[](int dial) { return float(dial*1023/127); };
        const int low=int(cutoff);
        base=std::lerp(index(low),index(low+1),cutoff-low);
        const auto atBase=[&](int position) {
            const auto target=[&](int dial) {
                return float(std::clamp(position+16*(dial-63),0,1024));
            };
            return std::lerp(target(int(depth)),target(int(depth)+1),depth-int(depth));
        };
        peak=std::min(1023.f,std::lerp(atBase(int(base)),atBase(int(base)+1),base-int(base)));
    }

    static double hertz(float index)
    {
        return 15.*std::pow(16000./15.,index/1024.);
    }

    static float position(double hz)
    {
        return float(std::log(hz/15.)/std::log(20000./15.));
    }
};

// Small-signal magnitude at a fixed rate, before drive and limiting. The
// editor evaluates these transfer functions without running a voice.
class FilterPreview
{
    using Complex=std::complex<double>;
    static constexpr double radians=std::numbers::pi/48000.;
public:
    FilterPreview(int type,float index,float resonance)
        : mode(type==5 ? 4 : type),r(resonance/127.)
    {
        const double hz=FilterSweep::hertz(index);
        if(mode==1)
        {
            const double t=2.*hz/48000.;
            pole=t*(3.6-1.6*t)-1.;
            feedback=r*std::exp((1.-.5*t*(4.3-2.5*t))*1.386249);
        }
        else if(mode==4)
        {
            const double cutoff=std::min(hz*1.5,21600.);
            const double g=std::tan(radians*cutoff*.5);
            pole=g/(1.+g);
            const double p=pole*.5;
            const double c=p*p/(1.-p*p);
            const double d=p/(1.-c);
            first=pole/(1.-pole*d);
            coupling=p*d;
            const double hp=30.*std::pow(4.,std::clamp(std::log(cutoff/100.)/std::log(3.),0.,1.));
            const double a=1./(1.+std::tan(radians*hp*.5));
            highPass=2.*a-1.;
            feedback=15.*r*a;
            direct=1.+feedback*c*d*first*(1.-slope);
        }
        else pole=2.*std::sin(radians*hz*.5);
    }

    double decibels(double hz) const
    {
        const Complex q=std::polar(1.,-radians*hz); // Half a sample.
        double gain;
        if(mode==1)
        {
            const auto z=q*q;
            const auto stage=.5*(1.+pole)*(1.+z)/(1.+pole*z);
            const auto cascade=stage*stage*stage*stage;
            gain=std::abs(cascade/(1.+feedback*z*cascade));
        }
        else if(mode==4)
        {
            // The diode inserts a zero between samples and reads stage 3
            // after the second substep. Stage 4 feeds the high-pass loop.
            gain=.65*(1.+3.*r)*std::abs(diode(q)-diode(-q));
        }
        else
        {
            // The two state-variable updates share the same input, so the
            // two half-rate images carry the factors (1+q) and (1-q).
            gain=.5*std::abs((1.+q)*stateVariable(q)-(1.-q)*stateVariable(-q));
        }
        return 20.*std::log10(std::max(gain,1.e-8));
    }

private:
    Complex stateVariable(Complex q) const
    {
        const auto diff=1.-q;
        const auto low=pole*pole*q,band=pole*diff,high=diff*diff;
        const auto output=mode==2 ? high : mode==3 ? band : low;
        return (1.-.7*r)*output/(high+std::max(1.-r,1.e-7)*q*band+low);
    }

    Complex diode(Complex q) const
    {
        // Eliminate the four coupled integrators of DiodeKernel. The
        // first stage has a different coupling to its input and its state.
        const auto integrator=(1.+q)/(1.+(2.*pole-1.)*q);
        const auto w=.5*pole*integrator;
        const auto w2=w*w;
        const auto correction=.5*coupling*(integrator+1.);
        const auto stage3=w2*(2.*w+first*correction)/
            ((1.-2.*w2)*(1.+correction)-2.*w2*(1.-w2));
        const auto hp=(1.-q)/(1.-highPass*q);
        return slope*stage3/(direct+feedback*hp*w*slope*stage3);
    }

    static constexpr double slope=9./7.; // Diode shaper at zero input.
    int mode;
    double r,pole,feedback{};
    double first{},coupling{},highPass{},direct{};
};
}
