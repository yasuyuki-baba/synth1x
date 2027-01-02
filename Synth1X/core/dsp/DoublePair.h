#pragma once
#include <array>

#if defined(_M_ARM64) && defined(_MSC_VER) && !defined(__clang__)
#include <arm64_neon.h>
#define SYNTH1X_DOUBLE_PAIR 1
#elif defined(__aarch64__) || defined(_M_ARM64)
#include <arm_neon.h>
#define SYNTH1X_DOUBLE_PAIR 1
#elif defined(__SSE2__) || defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2)
#include <emmintrin.h>
#define SYNTH1X_DOUBLE_PAIR 1
#else
#define SYNTH1X_DOUBLE_PAIR 0
#endif

#if SYNTH1X_DOUBLE_PAIR
namespace synth1x::dsp
{
    class DoublePair
    {
#if defined(__aarch64__) || defined(_M_ARM64)
        using Vector=float64x2_t;
        Vector v;
        explicit DoublePair(Vector source):v(source) {}
    public:
        DoublePair(double s):v(vdupq_n_f64(s)) {}
        DoublePair(double left,double right):v(vsetq_lane_f64(right,vdupq_n_f64(left),1)) {}
        friend DoublePair operator+(DoublePair a,DoublePair b){return DoublePair(vaddq_f64(a.v,b.v));}
        friend DoublePair operator-(DoublePair a,DoublePair b){return DoublePair(vsubq_f64(a.v,b.v));}
        friend DoublePair operator*(DoublePair a,DoublePair b){return DoublePair(vmulq_f64(a.v,b.v));}
        friend DoublePair operator/(DoublePair a,DoublePair b){return DoublePair(vdivq_f64(a.v,b.v));}
        DoublePair clamped() const
        {
            const auto hi=vdupq_n_f64(3.0),lo=vdupq_n_f64(-3.0);
            return DoublePair(vbslq_f64(vcgtq_f64(v,hi),hi,vbslq_f64(vcltq_f64(v,lo),lo,v)));
        }
        std::array<double,2> read() const { return {vgetq_lane_f64(v,0),vgetq_lane_f64(v,1)}; }
#else
        using Vector=__m128d;
        Vector v;
        explicit DoublePair(Vector source):v(source) {}
    public:
        DoublePair(double s):v(_mm_set1_pd(s)) {}
        DoublePair(double left,double right):v(_mm_set_pd(right,left)) {}
        friend DoublePair operator+(DoublePair a,DoublePair b){return DoublePair(_mm_add_pd(a.v,b.v));}
        friend DoublePair operator-(DoublePair a,DoublePair b){return DoublePair(_mm_sub_pd(a.v,b.v));}
        friend DoublePair operator*(DoublePair a,DoublePair b){return DoublePair(_mm_mul_pd(a.v,b.v));}
        friend DoublePair operator/(DoublePair a,DoublePair b){return DoublePair(_mm_div_pd(a.v,b.v));}
        DoublePair clamped() const
        {
            // On unordered input, SSE2 returns the second operand.
            return DoublePair(_mm_max_pd(_mm_set1_pd(-3.0),_mm_min_pd(_mm_set1_pd(3.0),v)));
        }
        std::array<double,2> read() const
        {
            std::array<double,2> lanes;
            _mm_storeu_pd(lanes.data(),v);
            return lanes;
        }
#endif
    };
}
#endif
