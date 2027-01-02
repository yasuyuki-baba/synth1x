#pragma once
#include <array>
#include <cstdint>

#if defined(SYNTH1X_DISABLE_STEREO_SIMD)
#define SYNTH1X_STEREO_SIMD 0
// GCC can fuse the established scalar recurrence on FMA targets.
#elif !defined(SYNTH1X_STEREO_STRICT_FP) && defined(__GNUC__) && !defined(__clang__) && (defined(__aarch64__) || defined(__FMA__))
#define SYNTH1X_STEREO_SIMD 0
#elif defined(_M_ARM64) && defined(_MSC_VER) && !defined(__clang__)
#include <arm64_neon.h>
#define SYNTH1X_STEREO_SIMD 1
#elif defined(__aarch64__) || defined(_M_ARM64)
#include <arm_neon.h>
#define SYNTH1X_STEREO_SIMD 1
#elif defined(__SSE2__) || defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2)
#include <emmintrin.h>
#define SYNTH1X_STEREO_SIMD 1
#else
#define SYNTH1X_STEREO_SIMD 0
#endif

// FIR and Pan need the scalar rounding on targets that can fuse their
// recurrences unless the build explicitly selects non-fused arithmetic.
#if SYNTH1X_STEREO_SIMD && ((!defined(__aarch64__) && !defined(_M_ARM64) && !defined(__FMA__)) || defined(SYNTH1X_STEREO_STRICT_FP))
#define SYNTH1X_STEREO_UNFUSED 1
#else
#define SYNTH1X_STEREO_UNFUSED 0
#endif

// Clang's NEON vectors can follow the same contraction policy as scalar FIR taps.
#if SYNTH1X_STEREO_UNFUSED || (SYNTH1X_STEREO_SIMD && defined(__aarch64__) && defined(__clang__))
#define SYNTH1X_STEREO_FIR 1
#else
#define SYNTH1X_STEREO_FIR 0
#endif

#if SYNTH1X_STEREO_SIMD
namespace synth1x::dsp
{
    // Two independent Float32 audio lanes. The caller keeps the operation
    // order within each lane and chooses the channels or cores being paired.
    class StereoFloat
    {
#if defined(__aarch64__) || defined(_M_ARM64)
        using Vector=float32x2_t;
        using Bits=uint32x2_t;
#else
        using Vector=__m128;
        using Bits=__m128;
#endif
        Vector value;
        explicit StereoFloat(Vector source):value(source) {}
    public:
        struct Mask { Bits bits; };

#if defined(__aarch64__) || defined(_M_ARM64)
        StereoFloat(float scalar=0.0f):value(vdup_n_f32(scalar)) {}
        StereoFloat(float left,float right):value(vset_lane_f32(right,vdup_n_f32(left),1)) {}
        friend StereoFloat operator+(StereoFloat a,StereoFloat b){return StereoFloat(vadd_f32(a.value,b.value));}
        friend StereoFloat operator-(StereoFloat a,StereoFloat b){return StereoFloat(vsub_f32(a.value,b.value));}
        friend StereoFloat operator*(StereoFloat a,StereoFloat b){return StereoFloat(vmul_f32(a.value,b.value));}
        friend StereoFloat operator/(StereoFloat a,StereoFloat b){return StereoFloat(vdiv_f32(a.value,b.value));}
        static Mask mask(bool left,bool right)
        { return {vset_lane_u32(right ? UINT32_MAX : 0,vdup_n_u32(left ? UINT32_MAX : 0),1)}; }
        static StereoFloat select(Mask mask,StereoFloat yes,StereoFloat no)
        { return StereoFloat(vbsl_f32(mask.bits,yes.value,no.value)); }
        StereoFloat clamped(float low,float high) const
        {
            const auto lo=vdup_n_f32(low),hi=vdup_n_f32(high);
            return StereoFloat(vbsl_f32(vclt_f32(value,lo),lo,vbsl_f32(vcgt_f32(value,hi),hi,value)));
        }
        StereoFloat absolute() const { return StereoFloat(vabs_f32(value)); }
        StereoFloat nonnegative() const
        {
            const auto zero=vdup_n_f32(0.0f);
            return StereoFloat(vbsl_f32(vclt_f32(value,zero),zero,value));
        }
        StereoFloat withoutSubnormals() const
        {
            const auto bits=vreinterpret_u32_f32(value);
            const auto exponentZero=vceq_u32(vand_u32(bits,vdup_n_u32(0x7f800000u)),vdup_n_u32(0));
            const auto mantissaZero=vceq_u32(vand_u32(bits,vdup_n_u32(0x007fffffu)),vdup_n_u32(0));
            return StereoFloat(vreinterpret_f32_u32(vbic_u32(bits,vbic_u32(exponentZero,mantissaZero))));
        }
        StereoFloat copySign(StereoFloat sign) const
        {
            return StereoFloat(vbsl_f32(vdup_n_u32(UINT32_C(0x80000000)),sign.value,value));
        }
        std::array<float,2> read() const { return {vget_lane_f32(value,0),vget_lane_f32(value,1)}; }
#else
        StereoFloat(float scalar=0.0f):value(_mm_set1_ps(scalar)) {}
        StereoFloat(float left,float right):value(_mm_setr_ps(left,right,0.0f,0.0f)) {}
        friend StereoFloat operator+(StereoFloat a,StereoFloat b){return StereoFloat(_mm_add_ps(a.value,b.value));}
        friend StereoFloat operator-(StereoFloat a,StereoFloat b){return StereoFloat(_mm_sub_ps(a.value,b.value));}
        friend StereoFloat operator*(StereoFloat a,StereoFloat b){return StereoFloat(_mm_mul_ps(a.value,b.value));}
        friend StereoFloat operator/(StereoFloat a,StereoFloat b){return StereoFloat(_mm_div_ps(a.value,b.value));}
        static Mask mask(bool left,bool right)
        { return {_mm_castsi128_ps(_mm_setr_epi32(left ? -1 : 0,right ? -1 : 0,0,0))}; }
        static StereoFloat select(Mask mask,StereoFloat yes,StereoFloat no)
        { return StereoFloat(_mm_or_ps(_mm_and_ps(mask.bits,yes.value),_mm_andnot_ps(mask.bits,no.value))); }
        StereoFloat clamped(float low,float high) const
        { return StereoFloat(_mm_max_ps(_mm_set1_ps(low),_mm_min_ps(_mm_set1_ps(high),value))); }
        StereoFloat absolute() const { return StereoFloat(_mm_andnot_ps(_mm_set1_ps(-0.0f),value)); }
        StereoFloat nonnegative() const { return StereoFloat(_mm_max_ps(_mm_setzero_ps(),value)); }
        StereoFloat withoutSubnormals() const
        {
            const auto bits=_mm_castps_si128(value);
            const auto zero=_mm_setzero_si128();
            const auto exponentZero=_mm_cmpeq_epi32(_mm_and_si128(bits,_mm_set1_epi32(0x7f800000)),zero);
            const auto mantissaZero=_mm_cmpeq_epi32(_mm_and_si128(bits,_mm_set1_epi32(0x007fffff)),zero);
            const auto subnormal=_mm_andnot_si128(mantissaZero,exponentZero);
            return StereoFloat(_mm_castsi128_ps(_mm_andnot_si128(subnormal,bits)));
        }
        StereoFloat copySign(StereoFloat sign) const
        {
            const auto signBit=_mm_set1_ps(-0.0f);
            return StereoFloat(_mm_or_ps(_mm_andnot_ps(signBit,value),_mm_and_ps(signBit,sign.value)));
        }
        std::array<float,2> read() const
        { return {_mm_cvtss_f32(value),_mm_cvtss_f32(_mm_shuffle_ps(value,value,1))}; }
#endif
        StereoFloat& operator+=(StereoFloat other) { return *this=*this+other; }
        friend class StereoFramePair;
#if defined(__aarch64__) && defined(__clang__) && !SYNTH1X_STEREO_UNFUSED
        friend void addTap(StereoFloat& sum,StereoFloat sample,float weight)
        { sum.value+=sample.value*weight; }
#endif
    };

#if SYNTH1X_STEREO_FIR
    // L0, R0, L1, R1. Each lane retains its own scalar accumulation order.
    class StereoFramePair
    {
#if defined(__aarch64__) || defined(_M_ARM64)
        float32x4_t value{};
    public:
        StereoFramePair()=default;
        StereoFramePair(StereoFloat first,StereoFloat second)
            : value(vcombine_f32(first.value,second.value)) {}
        StereoFramePair scaled(float weight) const
        { StereoFramePair result; result.value=vmulq_n_f32(value,weight); return result; }
        friend void addTap(StereoFramePair& sum,StereoFramePair sample,float weight)
        {
#if SYNTH1X_STEREO_UNFUSED
            sum.value=vaddq_f32(sum.value,vmulq_n_f32(sample.value,weight));
#else
            sum.value+=sample.value*weight;
#endif
        }
        std::array<StereoFloat,2> split() const
        { return {StereoFloat(vget_low_f32(value)),StereoFloat(vget_high_f32(value))}; }
#else
        __m128 value{};
    public:
        StereoFramePair()=default;
        StereoFramePair(StereoFloat first,StereoFloat second)
            : value(_mm_movelh_ps(first.value,second.value)) {}
        StereoFramePair scaled(float weight) const
        { StereoFramePair result; result.value=_mm_mul_ps(_mm_set1_ps(weight),value); return result; }
        friend void addTap(StereoFramePair& sum,StereoFramePair sample,float weight)
        { sum.value=_mm_add_ps(sum.value,sample.scaled(weight).value); }
        std::array<StereoFloat,2> split() const
        { return {StereoFloat(value),StereoFloat(_mm_movehl_ps(value,value))}; }
#endif
    };
#endif
}
#endif

namespace synth1x::dsp
{
    // Four independent FIR sums. Pair symmetric taps before applying the
    // coefficient, keeping the same order as each scalar convolution.
    inline void addSymmetricTap(std::array<float,4>& sum,const std::array<float,4>& a,
                                const std::array<float,4>& b,float weight) noexcept
    {
#if SYNTH1X_STEREO_FIR && (defined(__aarch64__) || defined(_M_ARM64))
        const auto pair=vaddq_f32(vld1q_f32(a.data()),vld1q_f32(b.data()));
        auto value=vld1q_f32(sum.data());
#if SYNTH1X_STEREO_UNFUSED
        value=vaddq_f32(value,vmulq_n_f32(pair,weight));
#else
        value+=pair*weight;
#endif
        vst1q_f32(sum.data(),value);
#elif SYNTH1X_STEREO_FIR
        const auto pair=_mm_add_ps(_mm_loadu_ps(a.data()),_mm_loadu_ps(b.data()));
        _mm_storeu_ps(sum.data(),_mm_add_ps(_mm_loadu_ps(sum.data()),_mm_mul_ps(pair,_mm_set1_ps(weight))));
#else
        for(int i=0;i<4;++i)sum[i]+=weight*(a[i]+b[i]);
#endif
    }
}
