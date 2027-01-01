#include <gtest/gtest.h>
#include "dsp/AudioOversampler.h"
#include "dsp/OscillatorSection.h"
#include "dsp/OutputPipeline.h"
#include "host/ProcessorBridge.h"
#include "SynthEngine.h"
#include "support/StateDocument.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <vector>
#include <bit>
#include <limits>

TEST(Oversampling, FirMatchesOrderedConvolutionAcrossEveryCursorAndReset)
{
    synth1x::dsp::OversamplingFilter filter;
    const auto& weights=synth1x::dsp::OversamplingFilter::coefficients();
    uint32_t random=1;
    for(int epoch=0;epoch<3;++epoch)
    {
        filter.reset();
        EXPECT_EQ(std::bit_cast<uint32_t>(filter.value()),0u);
        std::vector<float> input;
        for(int frame=0;frame<65*6;++frame)
        {
            random=random*1664525u+1013904223u;
            float sample=(static_cast<int>(random>>16)-32768)/65536.f;
            if(frame%17==0)sample=std::numeric_limits<float>::min();
            if(frame%53==0)sample=-0.f;
            input.push_back(sample);filter.push(sample);
            // Linear input history is independent of the filter's ring layout.
            const auto delayed=[&](int tap){return frame>=tap ? input[static_cast<size_t>(frame-tap)] : 0.f;};
            float expected=weights[32]*delayed(32);
            for(int tap=1;tap<65;tap+=2)expected+=weights[tap]*delayed(tap);
            const auto word=std::bit_cast<uint32_t>(expected);
            EXPECT_EQ(std::bit_cast<uint32_t>(filter.value()),word)<<epoch<<" / "<<frame;
            EXPECT_EQ(std::bit_cast<uint32_t>(filter.value()),word);
        }
    }
}

TEST(Oversampling, UpsamplingPhasesMatchZeroStuffedFirAcrossWrapAndReset)
{
    synth1x::dsp::AudioUpsamplingStage split;
    synth1x::dsp::OversamplingFilter reference;
    uint32_t random=7;
    for(int epoch=0;epoch<3;++epoch)
    {
        split.reset();
        reference.reset();
        for(int frame=0;frame<256;++frame)
        {
            random=random*1664525u+1013904223u;
            float input=(static_cast<int>(random>>16)-32768)/65536.f;
            if(frame<32 || frame>=192)input=0.0f;
            if(frame%17==0)input=std::numeric_limits<float>::min();
            if(frame%53==0)input=-0.0f;
            const auto actual=split.process(input);
            reference.push(input*2);
            EXPECT_EQ(std::bit_cast<uint32_t>(actual[0]),std::bit_cast<uint32_t>(reference.value()));
            reference.push(0.0f);
            EXPECT_EQ(std::bit_cast<uint32_t>(actual[1]),std::bit_cast<uint32_t>(reference.value()));
        }
    }
}

#if SYNTH1X_STEREO_FIR
TEST(Oversampling, PairedUpsamplingMatchesConsecutiveStereoFramesAcrossWrapAndReset)
{
    using namespace synth1x::dsp;
    std::array<AudioUpsamplingStage,2> reference;
    StereoUpsamplingPair paired;
    for(int epoch=0;epoch<2;++epoch)
    {
        for(auto& channel:reference)channel.reset();
        paired.reset();
        for(int i=0;i<97;++i)
        {
            const StereoFloat a(i*0.031f,-0.0f),b(-0.25f,(i%7)*0.13f);
            const auto frames=paired.process(a,b);
            for(int channel=0;channel<2;++channel)
            {
                const auto first=reference[channel].process(a.read()[channel]);
                const auto second=reference[channel].process(b.read()[channel]);
                for(int j=0;j<4;++j)
                {
                    const float expected=j<2 ? first[j] : second[j-2];
                    EXPECT_EQ(std::bit_cast<uint32_t>(frames[j].read()[channel]),std::bit_cast<uint32_t>(expected));
                }
            }
        }
    }
}
#endif

TEST(Oversampling, LinearSilenceSkipPreservesTailsAndResumesAcrossDriveChanges)
{
    using namespace synth1x::dsp;
    for(int factor:{2,4,8,16})
    {
        SCOPED_TRACE(factor);
        StereoOversampler continuous,skipping;
        continuous.setFactor(factor);
        skipping.setFactor(factor);
        for(int frame=0;frame<1024;++frame)
        {
            if(frame==700){continuous.reset();skipping.reset();}
            const float left=frame==12 || frame==650 ? 0.5f : 0.f;
            const float right=frame==380 || frame==800 ? -0.75f : 0.f;
            const bool useDrive=frame>=320 && frame<384;
            const auto kernel=[&](float* l,float* r,int size)
            {
                if(useDrive)for(int i=0;i<size;++i){l[i]+=0.1f;r[i]-=0.1f;}
            };
            const auto expected=continuous.process(left,right,kernel);
            const auto actual=useDrive ? skipping.process(left,right,kernel)
                                       : skipping.processLinear(left,right);
            for(int channel=0;channel<2;++channel)
                EXPECT_EQ(std::bit_cast<uint32_t>(actual[channel]),std::bit_cast<uint32_t>(expected[channel]))
                    <<frame<<" / "<<channel;
        }
    }
}

TEST(Oversampling, VoiceSilenceSkipMatchesContinuousDecimationAfterTailsAndReset)
{
    using namespace synth1x::dsp;
    for(bool extended:{false,true})
    for(int factor:{2,4,8,16})
    {
        SCOPED_TRACE(extended);
        SCOPED_TRACE(factor);
        VoiceAudioDownsampler continuous,skipping;
        VoiceDecimationTail tail;
        for(auto* filter:{&continuous,&skipping})
        {
            filter->setFactor(factor);
            filter->setExtendedFinalStage(extended);
        }
        std::array<float,16*127> left{},right{};
        const auto run=[&](int count,bool silent,bool expectSkip) {
            const bool skip=tail.skip(left.data(),right.data(),factor,count,silent);
            EXPECT_EQ(skip,expectSkip);
            for(int i=0;i<count;++i)
            {
                const float* l=left.data()+i*factor;
                const float* r=right.data()+i*factor;
                const auto expected=continuous.process(l,r);
                const auto actual=skip ? std::array<float,2>{} : skipping.process(l,r);
                for(int ch=0;ch<2;++ch)
                    EXPECT_EQ(std::bit_cast<uint32_t>(actual[ch]),std::bit_cast<uint32_t>(expected[ch]))<<i;
            }
        };
        run(31,true,true);
        for(float sample:{-.25f,-0.f,std::numeric_limits<float>::denorm_min()})
        {
            right[3*factor-1]=sample;
            run(3,true,false);
            right.fill(0);
            for(int n:{1,3,17,56})run(n,true,false);
            run(127,true,true);
            // The two ring cursors now differ. Exercise rounding across wraps
            // with distinct signals on both channels before the next tail.
            for(int i=0;i<127*factor;++i)
            {
                left[i]=(i%29-14)/29.f;
                right[i]=(i%37-18)/37.f;
            }
            run(127,false,false);
            left.fill(0);
            right.fill(0);
            run(127,true,false);
            continuous.reset();
            skipping.reset();
        }
    }
}

TEST(Oversampling, ImpulseDelayMatchesReportedLatencyAndDCGainStaysUnity)
{
    for(float rate:{44100.f,48000.f})
    for(int factor:synth1x::dsp::OversamplingSettings::factors)
    {
        SCOPED_TRACE(rate);
        SCOPED_TRACE(factor);
        auto bridge=std::make_unique<synth1x::host::ProcessorBridge>();
        bridge->prepare(rate,64);
        ASSERT_TRUE(bridge->setOversamplingFactor(factor));
        synth1x::dsp::VoiceAudioDownsampler voice;
        voice.setExtendedFinalStage(synth1x::dsp::OversamplingSettings::extendedVoiceDecimation(rate));
        synth1x::dsp::StereoOversampler output;
        voice.setFactor(factor);output.setFactor(factor);
        std::vector<double> impulse(512);
        for(int frame=0;frame<512;++frame)
        {
            std::array<float,16> input{};
            if(frame==0)input[0]=static_cast<float>(factor);
            const auto value=output.process(voice.process(input.data(),input.data())[0],0,[](float*,float*,int){});
            impulse[frame]=value[0];
        }
        const auto peak=std::max_element(impulse.begin(),impulse.end());
        EXPECT_EQ(std::distance(impulse.begin(),peak),bridge->latencySamples());
        float steady=0;
        for(int frame=0;frame<1024;++frame)
        {
            std::array<float,16> input{};input.fill(1.f);
            steady=output.process(voice.process(input.data(),input.data())[0],1,[](float*,float*,int){})[0];
        }
        EXPECT_NEAR(steady,1.f,2e-5f);
    }
}

TEST(Oversampling, ExtendedVoiceStageSuppressesFoldbackAtTwentyKilohertz)
{
    const auto rms=[](bool extended,double frequency) {
        synth1x::dsp::VoiceAudioDownsampler voice;
        voice.setFactor(2);
        voice.setExtendedFinalStage(extended);
        constexpr int warmup=512, measured=4410;
        constexpr double tau=6.283185307179586;
        double power=0;
        for(int frame=0;frame<warmup+measured;++frame)
        {
            std::array<float,2> input;
            for(int step=0;step<2;++step)
                input[step]=static_cast<float>(std::sin(tau*frequency*(2*frame+step)/88200));
            const float sample=voice.process(input.data(),input.data())[0];
            if(frame>=warmup)power+=double(sample)*sample;
        }
        return std::sqrt(power/measured);
    };
    EXPECT_GT(rms(true,20000),0.70);
    EXPECT_LT(rms(true,24100),0.1*rms(false,24100));
}

TEST(Oversampling, CubicShapingSuppressesFoldedThirdHarmonicAtEveryHigherFactor)
{
    constexpr double rate=44100,frequency=12000,alias=8100,pi=3.14159265358979323846;
    double reference=0;
    for(int factor:synth1x::dsp::OversamplingSettings::factors)
    {
        SCOPED_TRACE(factor);
        synth1x::dsp::StereoOversampler sampler;sampler.setFactor(factor);
        double re=0,im=0;
        for(int frame=0;frame<12288;++frame)
        {
            const float input=static_cast<float>(std::sin(2*pi*frequency*frame/rate));
            const float value=sampler.process(input,input,[](float* l,float* r,int n) {
                for(int i=0;i<n;++i){l[i]=l[i]*l[i]*l[i];r[i]=r[i]*r[i]*r[i];}
            })[0];
            if(frame<4096)continue;
            const double window=.5-.5*std::cos(2*pi*(frame-4096)/8191);
            re+=window*value*std::cos(2*pi*alias*frame/rate);
            im+=window*value*std::sin(2*pi*alias*frame/rate);
        }
        const double magnitude=std::hypot(re,im);
        if(factor==1){reference=magnitude;ASSERT_GT(reference,100);}
        else EXPECT_LT(magnitude,reference*.02);
    }
}

static void checkOutputFoldback(synth1x::MultiEffectType type,std::array<float,3> dials,
    int frequency,std::array<int,2> bins,double minimumNative,double maximumOversampled)
{
    constexpr int rate=48000, block=256;
    constexpr double pi=3.14159265358979323846;
    for(int factor:{1,2,4,8,16})
    {
        SCOPED_TRACE(factor);
        auto pipeline=std::make_unique<synth1x::dsp::OutputPipeline>();
        pipeline->setOversamplingFactor(factor);
        pipeline->prepareGain(rate,false);
        pipeline->prepareProcessors(rate,false);
        pipeline->prepareEffects({rate,block,2},false,false);
        synth1x::dsp::OutputPipelineSettings settings;
        settings.nativeMultiEffectType=type;
        settings.nativeMultiEffectDials=dials;
        synth1x::dsp::OutputProcessContext context;
        context.sampleRate=rate;
        synth1x::audio::AudioBuffer<float> audio(2,block);
        std::array<double,2> real{},imag{};
        for(int start=0;start<rate+4096;start+=block)
        {
            for(int i=0;i<block;++i)
            {
                const float sample=static_cast<float>(.25*std::sin(2*pi*frequency*(start+i)/rate));
                audio.setSample(0,i,sample);
                audio.setSample(1,i,sample*.75f);
            }
            pipeline->process(audio,0,block,settings,context,{});
            for(int i=0;i<block && start+i<rate+4096;++i)
            {
                if(start+i<4096)continue;
                for(size_t j=0;j<bins.size();++j)
                {
                    const double phase=2*pi*bins[j]*(start+i)/rate;
                    real[j]+=audio.getSample(0,i)*std::cos(phase);
                    imag[j]+=audio.getSample(0,i)*std::sin(phase);
                }
            }
        }
        const double lower=std::hypot(real[0],imag[0]),folded=std::hypot(real[1],imag[1]);
        ASSERT_GT(lower,100);
        if(factor==1)EXPECT_GT(folded/lower,minimumNative);
        else EXPECT_LT(folded/lower,maximumOversampled);
    }
}

TEST(Oversampling, OutputRingSuppressesTheFoldedUpperSideband)
{
    // At full wet and the maximum 8 kHz setting, the 19 kHz carrier gives
    // an 11 kHz lower sideband and a 27 kHz upper sideband folding to 21 kHz.
    checkOutputFoldback(synth1x::MultiEffectType::RingModulator,{127,0,127},19000,{11000,21000},.2,.02);
}

TEST(Oversampling, FastCompressorSuppressesTheFoldedThirdHarmonic)
{
    // An 11 kHz input produces a third harmonic at 33 kHz, folding to 15 kHz.
    checkOutputFoldback(synth1x::MultiEffectType::Compressor,{96,0,30},11000,{11000,15000},.01,.001);
}

TEST(Oversampling, CompressorKeepsItsTimeConstantAndHistoryAcrossQualityChanges)
{
    synth1x::dsp::MultiEffect effect;
    effect.prepare(48000);
    effect.setDials(0,0,64);
    // Constant input above the -20 dB threshold. A 0.1 ms envelope has
    // the same value after the same elapsed time at every internal rate.
    constexpr float input=.5f;
    const double gain=std::pow(10.,(30.*64/127-20)/20);
    double elapsed=0;
    for(int factor:{1,8,2,16,4,1})
    {
        effect.setOversamplingFactor(factor);
        std::array<float,16> samples;
        samples.fill(input);
        effect.process(synth1x::MultiEffectType::Compressor,samples.data(),nullptr,factor,false);
        elapsed+=1./48000;
        const double envelope=(input-.1)*(1-std::exp(-elapsed/.0001));
        EXPECT_NEAR(samples[factor-1],gain*.1*input/(.1+envelope),2e-6);
    }
}

TEST(Oversampling, CompressorPreservesTheHostAttackAtEveryPhase)
{
    using synth1x::dsp::MultiEffect;
    constexpr auto type=synth1x::MultiEffectType::Compressor;
    MultiEffect reference,oversampled;
    for(auto* effect:{&reference,&oversampled})
    {
        effect->prepare(48000);
        effect->setDials(96,0,30);
    }
    for(int factor:{1,8,2,16,4,1})
    {
        oversampled.setOversamplingFactor(factor);
        for(int frame=0;frame<32;++frame)
        {
            // Give the other phases different transients so shared state,
            // including stale state after a switch, would change the attack.
            const float input=frame<3 ? .7f : -.01f;
            std::array<float,16> left{},right{};
            left[0]=input;
            right.fill(input);
            float expected=input;
            reference.process(type,&expected,nullptr,1,false);
            oversampled.process(type,left.data(),right.data(),factor,false);
            EXPECT_FLOAT_EQ(left[0],expected);
            for(int i=0;i<factor;++i)EXPECT_FLOAT_EQ(right[i],expected);
        }
    }
}

TEST(Oversampling, CompressorDrainsItsFirAndResetsBeforeTheNextBurst)
{
    using namespace synth1x::dsp;
    constexpr int rate=48000,block=256;
    auto pipeline=std::make_unique<OutputPipeline>();
    pipeline->setOversamplingFactor(8);
    pipeline->prepareGain(rate,false);
    pipeline->prepareProcessors(rate,false);
    pipeline->prepareEffects({rate,block,2},false,false);
    OutputPipelineSettings settings;
    settings.nativeMultiEffectType=synth1x::MultiEffectType::Compressor;
    settings.nativeMultiEffectDials={96,127,16};
    OutputProcessContext context;
    context.sampleRate=rate;
    synth1x::audio::AudioBuffer<float> audio(2,block);
    auto burst=[&] {
        // Settle the master gain. The gap is shorter than the 200 ms detector time.
        context.inputSilent=true;
        for(int i=0;i<10;++i)
        {
            audio.clear();
            pipeline->process(audio,0,block,settings,context,{});
        }
        audio.clear();
        for(int i=block-32;i<block;++i)audio.setSample(0,i,.1f);
        context.inputSilent=false;
        pipeline->process(audio,0,block,settings,context,{});
        // The burst's peak arrives in the following silent block.
        audio.clear();
        context.inputSilent=true;
        pipeline->process(audio,0,block,settings,context,{});
        return audio.getMagnitude(0,block);
    };
    const auto first=burst();
    ASSERT_GT(first,.01f);
    EXPECT_NEAR(burst(),first,first*1e-4f);
}

TEST(Oversampling, OutputRingDrainsItsFirBeforePausingTheClock)
{
    constexpr int rate=48000, factor=4, block=256;
    using namespace synth1x::dsp;
    auto pipeline=std::make_unique<OutputPipeline>();
    pipeline->setOversamplingFactor(factor);
    pipeline->prepareGain(rate,false);
    pipeline->prepareProcessors(rate,false);
    pipeline->prepareEffects({rate,block,2},false,false);
    OutputPipelineSettings settings;
    settings.nativeMultiEffectType=synth1x::MultiEffectType::RingModulator;
    settings.nativeMultiEffectDials={75,0,25};
    OutputProcessContext context;
    context.sampleRate=rate;
    synth1x::audio::AudioBuffer<float> audio(2,block);
    audio.clear();
    context.inputSilent=true;
    pipeline->process(audio,0,block,settings,context,{});
    const auto initial=pipeline->multiEffectState();
    context.inputSilent=false;
    // Place the impulse close enough to the boundary for the next block to
    // contain the delayed peak, even though its input is silent.
    constexpr int position=block-20;
    audio.setSample(0,position,.25f);
    audio.setSample(1,position,.25f);
    pipeline->process(audio,0,block,settings,context,{});
    EXPECT_NE(pipeline->multiEffectState(),initial);
    context.inputSilent=true;
    audio.clear();
    pipeline->process(audio,0,block,settings,context,{});
    const auto* first=audio.getReadPointer(0);
    const auto peak=std::max_element(first,first+block,[](float a,float b){return std::abs(a)<std::abs(b);});
    EXPECT_EQ(std::distance(first,peak),position+2*OversamplingSettings::decimationLatency(factor)-block);
    const float impulsePeak=std::abs(*peak);
    EXPECT_GT(impulsePeak,.01f);
    const auto drained=pipeline->multiEffectState();
    for(int i=0;i<3;++i)
    {
        audio.clear();
        pipeline->process(audio,0,block,settings,context,{});
        EXPECT_EQ(pipeline->multiEffectState(),drained);
        // Downstream tone/EQ can still emit a small tail after Ring has stopped.
        EXPECT_LT(audio.getMagnitude(0,block),impulsePeak*1e-4f);
    }
}

TEST(Oversampling, StateRetainsQualityWithoutChangingPatchOrParameterIdentities)
{
    auto p=std::make_unique<synth1x::host::ProcessorBridge>();
    const auto patch=p->savePatch();const auto old=p->saveState();
    EXPECT_EQ(p->oversamplingFactor(),1);EXPECT_EQ(p->latencySamples(),0);
    EXPECT_EQ(stateinspection::attribute(*stateinspection::document(*p),"oversamplingFactor"),"");
    for(int factor:synth1x::dsp::OversamplingSettings::factors)
    {
        ASSERT_TRUE(p->setOversamplingFactor(factor));
        const auto bytes=p->saveState();auto restored=std::make_unique<synth1x::host::ProcessorBridge>();
        ASSERT_TRUE(restored->tryRestoreState(bytes.data(),static_cast<int>(bytes.size())));
        EXPECT_EQ(restored->oversamplingFactor(),factor);
        EXPECT_EQ(restored->savePatch(),patch);EXPECT_EQ(restored->parameterCount,129);
        std::string error;ASSERT_TRUE(restored->loadPatch(patch,error));
        EXPECT_EQ(restored->oversamplingFactor(),factor);
    }
    ASSERT_TRUE(p->tryRestoreState(old.data(),static_cast<int>(old.size())));EXPECT_EQ(p->oversamplingFactor(),1);
    ASSERT_TRUE(p->setOversamplingFactor(4));const auto before=p->saveState();
    for(const char* invalid:{"0","3","32","nan","2.5","-2"})
    {
        auto xml=stateinspection::document(*p);xml->RootElement()->SetAttribute("oversamplingFactor",invalid);
        const auto bytes=stateinspection::bytes(*xml);
        EXPECT_FALSE(p->tryRestoreState(bytes.data(),static_cast<int>(bytes.size())));EXPECT_EQ(p->saveState(),before);
    }
    EXPECT_FALSE(p->setOversamplingFactor(3));EXPECT_EQ(p->oversamplingFactor(),4);
}

TEST(Oversampling, EveryFactorKeepsControlClocksAndEnvelopeTimeAtTheHostRate)
{
    for(int factor:{2,4,8,16})
    {
        SCOPED_TRACE(factor);
        auto base=std::make_unique<synth1x::host::ProcessorBridge>();
        auto high=std::make_unique<synth1x::host::ProcessorBridge>();
        const std::string patch="Quality clocks\nver=113\n0,0\n1,4\n25,60\n28,50\n57,1\n41,4\n42,5\n43,60\n44,90\n59,1\n31,2\n33,11\n34,90\n";
        std::string error;ASSERT_TRUE(base->loadPatch(patch,error));ASSERT_TRUE(high->loadPatch(patch,error));
        ASSERT_TRUE(high->setOversamplingFactor(factor));base->prepare(44100,64);high->prepare(44100,64);
        std::array<float,64> a{},b{},c{},d{};
        ASSERT_TRUE(base->enqueueMidi(7,0x90,60,100));ASSERT_TRUE(high->enqueueMidi(7,0x90,60,100));
        double energy=0;
        for(int block=0;block<80;++block)
        {
            ASSERT_TRUE(base->process(a.data(),b.data(),64,120));ASSERT_TRUE(high->process(c.data(),d.data(),64,120));
            for(float value:c){ASSERT_TRUE(std::isfinite(value));energy+=double(value)*value;}
            for(int slot=0;slot<2;++slot)
            {
                const auto& x=base->engineForInspection().getNativeLfoClock(slot);
                const auto& y=high->engineForInspection().getNativeLfoClock(slot);
                EXPECT_EQ(x.counter,y.counter);EXPECT_EQ(x.period,y.period);
            }
            for(size_t core=0;core<32;++core)
            {
                std::array<int,13> x{},y{};
                ASSERT_TRUE(base->engineForInspection().readCoreEnvelopeWords(core,x));
                ASSERT_TRUE(high->engineForInspection().readCoreEnvelopeWords(core,y));EXPECT_EQ(x,y);
            }
        }
        EXPECT_GT(energy,1e-8);
    }
}

TEST(Oversampling, AllFactorsKeepTheAudibleFundamentalAndDrainNoteOff)
{
    double referenceFrequency=0;
    for(int factor:synth1x::dsp::OversamplingSettings::factors)
    {
        SCOPED_TRACE(factor);
        auto processor=std::make_unique<synth1x::host::ProcessorBridge>();
        std::string error;
        ASSERT_TRUE(processor->loadPatch("Quality tone\nver=113\n0,0\n5,0\n25,0\n26,0\n27,127\n28,0\n19,127\n21,64\n20,0\n23,0\n57,0\n58,0\n59,0\n65,0\n66,0\n77,0\n73,0\n9,0\n",error));
        // Exercise the continuous format as well as the legacy loading adapter.
        const auto continuous=processor->savePatch();ASSERT_TRUE(processor->loadPatch(continuous,error));
        ASSERT_TRUE(processor->setOversamplingFactor(factor));processor->prepare(44100,128);
        ASSERT_TRUE(processor->enqueueMidi(0,0x90,69,100));
        std::array<float,128> left{},right{};std::vector<double> crossings;float previous=0;
        for(int block=0;block<120;++block)
        {
            ASSERT_TRUE(processor->process(left.data(),right.data(),128,120));
            for(int i=0;i<128;++i)
            {
                const float value=left[i];ASSERT_TRUE(std::isfinite(value));
                if(block>30 && previous<0 && value>=0)
                    crossings.push_back(block*128+i-1+(-previous)/(value-previous));
                previous=value;
            }
        }
        ASSERT_GT(crossings.size(),20u);
        const double frequency=(crossings.size()-1)*44100/(crossings.back()-crossings.front());
        if(factor==1)referenceFrequency=frequency;
        EXPECT_NEAR(frequency,referenceFrequency,.02);
        ASSERT_TRUE(processor->enqueueMidi(17,0x80,69,0));
        for(int block=0;block<80;++block)ASSERT_TRUE(processor->process(left.data(),right.data(),128,120));
        for(float value:left)EXPECT_LT(std::abs(value),1e-5f);
    }
}

TEST(Oversampling, FmSyncCentersTheAudibleResetAndReducesTheShiftAtHigherDepths)
{
    using synth1x::dsp::OscillatorSection;
    synth1x::WaveTableBank bank;
    bank.loadNative(48000);
    const auto sine=[](double cycles){return std::sin(2*std::acos(-1.)*cycles);};
    // OSC2 starts at +1. Place the modulated master crossing exactly 1/4
    // frame in. The centered reset is at 3/4, halfway back to the native
    // boundary at 7/8, and finally on the boundary for deep FM.
    struct Case { float depthRatio; double resetTime; };
    for(int factor:{1,2,4,8,16})
    for(const auto [ratio,reset]:{Case{.25f,.75},Case{.5f,.75},Case{.75f,.875},Case{1.f,1.},Case{1.25f,1.}})
    {
        SCOPED_TRACE(factor);
        SCOPED_TRACE(ratio);
        const float depth=ratio/8,advance=1.f/8+depth,start=1-advance/4;
        OscillatorSection osc;
        osc.prepare({48000,64,2});
        osc.params={3,3};
        osc.osc1.resetPhase(start);
        osc.osc2.resetPhase(.25f);
        const OscillatorSection::Input input{.firstFrequency=6000,.secondFrequency=12000,
            .mix=.5f,.fmDepth=depth*synth1x::kPhaseScale27,.sync=true,.bank=&bank,.correctFmPhase=true};
        std::array<float,16> samples{};
        osc.processFrame(samples.data(),factor,input);

        // Both the mix and the within-frame FM drive use the shifted slave.
        const double crossing=factor==1 ? 1. : reset;
        const auto slave=[&](double t){return sine(t<crossing ? .25+t/4 : (t-crossing)/4);};
        double mean=0;
        for(int i=0;i<factor;++i)mean+=slave(double(i)/factor)/factor;
        double phase=start;
        for(int i=0;i<factor;++i)
        {
            const double second=slave(double(i)/factor);
            EXPECT_NEAR(samples[i],.5*(sine(phase)+second),2e-6);
            phase+=(advance+depth*(second-mean))/factor;
        }
        // Only the slave carries its elapsed time into the next frame.
        osc.processFrame(samples.data(),factor,input);
        EXPECT_NEAR(samples[0],.5*(sine(start+advance)+slave(1.)),2e-6);
    }
}

TEST(Oversampling, DeepFmSyncKeepsNativeSlaveReadsAtHostBoundaries)
{
    using synth1x::dsp::OscillatorSection;
    synth1x::WaveTableBank bank;
    bank.loadNative(48000);
    // Non-integral periods exercise the native nonzero slave reset phase.
    const OscillatorSection::Input input{.firstFrequency=523.25f,.secondFrequency=1571.5f,
        .mix=1,.fmDepth=1<<22,.sync=true,.bank=&bank,.correctFmPhase=true};
    for(int factor:{2,4,8,16})
    {
        OscillatorSection native,fine;
        for(auto* osc:{&native,&fine})
        {
            osc->prepare({48000,64,2});
            osc->params={3,3};
        }
        std::array<float,16> samples{};
        for(int frame=0;frame<512;++frame)
        {
            fine.processFrame(samples.data(),factor,input);
            ASSERT_EQ(samples[0],native.processSample(input))<<factor<<" / "<<frame;
        }
    }
}

TEST(Oversampling, FmSyncPhysicalPhasesSurviveQualityChangesAndMidiHistory)
{
    auto base=std::make_unique<synth1x::host::ProcessorBridge>();
    auto high=std::make_unique<synth1x::host::ProcessorBridge>();
    const std::string patch="Phase quality\nver=113\n0,0\n1,3\n2,80\n3,64\n4,1\n45,100\n6,1\n76,80\n73,1\n74,64\n25,0\n26,0\n27,127\n28,60\n19,100\n20,50\n23,70\n77,1\n78,2\n79,90\n80,64\n81,80\n59,0\n57,0\n58,0\n65,0\n66,0\n9,0\n";
    std::string error;ASSERT_TRUE(base->loadPatch(patch,error));ASSERT_TRUE(high->loadPatch(patch,error));
    ASSERT_TRUE(high->setOversamplingFactor(16));base->prepare(48000,64);high->prepare(48000,64);
    std::array<float,64> a{},b{},c{},d{};double energy=0;
    for(int block=0;block<240;++block)
    {
        auto event=[&](int offset,int status,int note,int value){ASSERT_TRUE(base->enqueueMidi(offset,status,note,value));ASSERT_TRUE(high->enqueueMidi(offset,status,note,value));};
        if(block==0)event(7,0x90,72,100);
        if(block==25)event(11,0xe0,0,80);
        if(block==40)event(19,0x90,84,100);
        if(block==60)event(23,0x80,72,0);
        if(block==90)event(3,0xb0,1,100);
        if(block==120)event(31,0x80,84,0);
        if(block==130)event(9,0x90,36,110);
        if(block==170)event(1,0x80,36,0);
        if(block%30==0)ASSERT_TRUE(high->setOversamplingFactor((std::array<int,5>{1,2,4,8,16})[(block/30)%5]));
        ASSERT_TRUE(base->process(a.data(),b.data(),64,120));ASSERT_TRUE(high->process(c.data(),d.data(),64,120));
        for(size_t core=0;core<32;++core){std::array<uint32_t,9> x{},y{};ASSERT_TRUE(base->engineForInspection().readCoreWords(core,x));ASSERT_TRUE(high->engineForInspection().readCoreWords(core,y));ASSERT_EQ(x,y);}
        for(float v:c){ASSERT_TRUE(std::isfinite(v));energy+=double(v)*v;}
    }
    EXPECT_GT(energy,1e-6);
}

template<bool extended>
static void checkStereoDownsampling()
{
    using namespace synth1x::dsp;
    StereoDownsampler<extended> stereo;
    std::array<OversamplingDownsampler<float,extended>,2> scalar;
    stereo.setExtendedFinalStage(extended);
    for(auto& channel:scalar)channel.setExtendedFinalStage(extended);
    for(int factor:{1,2,4,8,16,2,1})
    {
        stereo.setFactor(factor);
        for(auto& channel:scalar)channel.setFactor(factor);
        for(int frame=0;frame<144;++frame)
        {
            if(frame==73)
            {
                stereo.reset();
                for(auto& channel:scalar)channel.reset();
            }
            std::array<float,16> left{},right{};
            for(int i=0;i<factor;++i)
            {
                left[i]=i%9 ? static_cast<float>((frame+i*7)%29-14)*0.03125f : -0.0f;
                right[i]=i%5 ? static_cast<float>((frame+i*11)%43-21)*0.015625f : 0.0f;
            }
            const auto pair=stereo.process(left.data(),right.data());
            EXPECT_EQ(std::bit_cast<uint32_t>(pair[0]),std::bit_cast<uint32_t>(scalar[0].process(left)));
            EXPECT_EQ(std::bit_cast<uint32_t>(pair[1]),std::bit_cast<uint32_t>(scalar[1].process(right)));
        }
    }
}

TEST(Oversampling, StereoDownsamplingMatchesIndependentChannelsAcrossFactorChanges)
{
    checkStereoDownsampling<false>();
    checkStereoDownsampling<true>();
}
