#include "EditorControls.h"
#include "EditorControlTags.h"
#include "EditorStyle.h"
#include "PreviewDrag.h"
#include "editor/EditorValueDisplay.h"
#include "editor/EffectsPreview.h"
#include "editor/EnvelopePreview.h"
#include "editor/FilterPreview.h"
#include "editor/VoicePreview.h"
#include "editor/WavePreview.h"
#include <optional>

namespace synth1x::editor::native
{
namespace
{
float plotUnit(const IGraphics& g) { return 1.f/std::min(1.f,g.GetDrawScale()); }

IRECT plotBounds(IRECT frame,float unit,float horizontalInset=18.f)
{
    return frame.GetHPadded(-horizontalInset*unit).GetVPadded(-18*unit);
}

// Keep drawing and hit testing on the same split, including ADSR-only views.
IRECT splitFilter(IRECT& adsr,float unit)
{
    if(adsr.W()<390*unit) return {};
    auto response=adsr;
    const float split=adsr.L+.54f*adsr.W();
    response.R=split-14*unit;
    adsr.L=split+14*unit;
    return response;
}

// Normalized coordinates with the origin in the bottom left. Keep the
// legends and strokes legible when the host scales the canvas down.
struct Plot
{
    IGraphics& g;
    IRECT bounds;
    NativeAppearance colors;
    float unit;
    int sampleRate;

    float x(float u) const { return bounds.L+u*bounds.W(); }
    float y(float v) const { return bounds.B-v*bounds.H(); }

    Plot framed(float horizontalInset=18.f) const
    {
        g.FillRoundRect(colors.display,bounds,4.f);
        g.DrawRoundRect(colors.controlEdge,bounds,4.f,nullptr,.8f*unit);
        const auto box=plotBounds(bounds,unit,horizontalInset);
        return {g,box,colors,unit,sampleRate};
    }

    void grid(int columns=16,int zero=2) const
    {
        for(int i=0;i<=columns;++i)
        {
            const float edge=x(float(i)/columns);
            g.DrawLine(colors.text.WithOpacity(i%4==0 ? .12f : .055f),edge,bounds.T,edge,bounds.B);
        }
        for(int i=0;i<=4;++i)
            g.DrawLine(colors.text.WithOpacity(i==zero ? .20f : .09f),bounds.L,y(i*.25f),bounds.R,y(i*.25f));
    }

    void label(float u,const char* text,IColor color,bool above=false) const
    {
        const float cy=above ? bounds.T-10*unit : bounds.B+10*unit;
        g.DrawText(IText(12*unit,color,"Synth1XUIBold"),text,IRECT(x(u)-70*unit,cy-9*unit,x(u)+70*unit,cy+9*unit));
    }

    void dot(float u,float v,IColor ink) const
    {
        g.FillCircle(colors.display,x(u),y(v),3.6f*unit);
        g.DrawCircle(ink,x(u),y(v),3.6f*unit,nullptr,1.7f*unit);
    }

    void handle(float u,float v,IColor ink) const
    {
        g.FillCircle(ink.WithOpacity(.17f),x(u),y(v),8.f*unit);
        dot(u,v,ink);
    }

    template<class Sample>
    void trace(IColor ink,Sample sample,std::optional<float> baseline=.5f,float end=1.f) const
    {
        constexpr int steps=512;
        std::array<float,steps+1> points;
        for(int i=0;i<=steps;++i) points[i]=y(sample(end*i/steps));
        // Build the closed fill and open stroke separately. NanoVG caches a
        // path on first use, so extending a preserved stroke loses the baseline.
        const auto curve=[&] {
            g.PathClear();
            g.PathMoveTo(x(0),points.front());
            for(int i=1;i<=steps;++i) g.PathLineTo(x(end*i/steps),points[i]);
        };
        if(baseline)
        {
            curve();
            g.PathLineTo(x(end),y(*baseline));
            g.PathLineTo(x(0),y(*baseline));
            g.PathClose();
            g.PathFill(IPattern::CreateLinearGradient(0,bounds.T,0,bounds.B,
                {{ink.WithOpacity(.23f),0.f},{ink.WithOpacity(.055f),1.f}}));
        }
        curve();
        // Sharp notches and sample-and-hold edges must stay inside the plot.
        IStrokeOptions stroke;
        stroke.mJoinOption=ELineJoin::Round;
        g.PathStroke(ink,2*unit,stroke);
    }
};

enum class PreviewFrame { single, custom };

// iPlug updates linked values on automation, parameter edits and state
// recall. Only the EQ also depends on the output rate published at reset.
template<std::size_t N,PreviewFrame frame=PreviewFrame::single>
class SectionPreview final : public IControl
{
    using DrawPlot=void(*)(const Plot&,std::array<float,N>);
    DrawPlot drawPlot;
    const std::atomic<int>* outputRate;
    int lastRate=48000;
public:
    SectionPreview(std::array<int,N> parameters,DrawPlot draw,const std::atomic<int>* rate=nullptr)
        : IControl(IRECT()),drawPlot(draw),outputRate(rate)
    {
        mIgnoreMouse=true;
        SetNVals(N);
        for(int i=0;i<NVals();++i) SetParamIdx(parameters[i],i);
        Hide(true);
    }

    bool IsDirty() override
    {
        return IControl::IsDirty() || (outputRate && !IsHidden()
            && outputRate->load(std::memory_order_relaxed)!=lastRate);
    }

    std::array<float,N> dials() const
    {
        std::array<float,N> values{};
        // Match the bridge's normalized precision on both edits and A/B recall.
        for(int i=0;i<NVals();++i)
        {
            const float normalized=static_cast<float>(GetValue(i));
            values[i]=float(GetParam(i)->FromNormalized(normalized));
        }
        return values;
    }

    void Draw(IGraphics& g) override
    {
        if(outputRate) lastRate=outputRate->load(std::memory_order_relaxed);
        const Plot area{g,mRECT.GetPadded(-1.f),controlAppearance(*this),plotUnit(g),lastRate};
        drawPlot(frame==PreviewFrame::single ? area.framed() : area,dials());
    }
};

// Keep both directions in a dedicated lane between the two waveforms.
void oscillatorLinks(const Plot& lane,const OscillatorPreview& wave)
{
    const float u=lane.unit;
    enum class Link { fm,sync,ring };
    const auto link=[&](const char* name,IColor ink,float y,Link mode) {
        const bool toFirst=mode!=Link::sync;
        const float start=lane.x(toFirst ? .87f : .13f);
        const float end=lane.x(toFirst ? .13f : .87f);
        lane.g.DrawText(IText(12*u,ink,"Synth1XUIBold"),name,
                        IRECT(lane.bounds.L,y-19*u,lane.bounds.R,y-3*u));
        lane.g.DrawLine(ink,start,y,end,y,nullptr,1.5f*u);
        lane.g.FillCircle(ink,start,y,2*u);
        if(mode==Link::ring) lane.g.FillCircle(ink,end,y,2*u);
        else
        {
            const float base=end+(toFirst ? 7 : -7)*u;
            lane.g.FillTriangle(ink,end,y,base,y-4*u,base,y+4*u);
        }
    };
    const bool upper=wave.fmActive || wave.ringActive;
    const float middle=lane.bounds.MH()+5*u;
    const float offset=upper && wave.syncActive ? std::min(24*u,lane.bounds.H()*.24f) : 0.f;
    if(wave.ringActive) link("RING",lane.colors.text,middle-offset,Link::ring);
    else if(wave.fmActive) link("FM",lane.colors.displayText,middle-offset,Link::fm);
    if(wave.syncActive) link("SYNC",lane.colors.accent,middle+offset,Link::sync);
}

void oscillatorMix(const Plot& p,const OscillatorPreview& wave)
{
    const float u=p.unit;
    const auto ink=p.colors.displayText;
    const auto muted=p.colors.muted;
    const float scale=.46f/std::max({1.f,wave.peak,wave.directPeak});
    p.grid();
    if(wave.showDirect)
    {
        const float y=p.bounds.T-10*u;
        p.g.DrawLine(muted,p.x(.77f)-46*u,y,p.x(.77f)-33*u,y,nullptr,1.5f*u);
        p.g.DrawLine(ink,p.x(.23f)-43*u,y,p.x(.23f)-30*u,y,nullptr,2*u);
        p.label(.77f,"UNLINKED",muted,true);
        p.trace(muted.WithOpacity(.58f),[&](float x) {
            return .5f+scale*wave.direct[int(x*wave.steps)];
        },std::nullopt);
    }
    p.label(wave.showDirect ? .23f : .5f,"MIX  (C4)",ink,true);

    // A strong FM signal can trigger resets on consecutive frames. Keep
    // the first mark in each cluster so the trace stays readable.
    float last=p.bounds.L-6*u;
    if(wave.syncActive) for(int i=1;i<=wave.steps;++i)
    {
        if(!wave.resets[i]) continue;
        const float x=p.x(float(i)/wave.steps);
        if(x-last<6*u) continue;
        last=x;
        p.g.DrawDottedLine(p.colors.accent.WithOpacity(.62f),x,p.bounds.T,x,p.bounds.B,nullptr,u,3*u);
        p.g.FillTriangle(p.colors.accent,x-3*u,p.bounds.T,x+3*u,p.bounds.T,x,p.bounds.T+4*u);
    }
    p.trace(ink,[&](float x){return .5f+scale*wave.samples[int(x*wave.steps)];});
    p.label(.03f,"0 ms",muted);
    p.label(.96f,"10.7 ms",muted);

    // The bar shows the Mix dial, independent of waveform peak levels.
    const float center=p.x(.48f),y=p.bounds.B+10*u;
    const float half=std::min(64*u,.16f*p.bounds.W());
    const float marker=center-half+2*half*wave.balance;
    p.g.DrawLine(muted.WithOpacity(.55f),center-half,y,center+half,y,nullptr,2*u);
    p.g.FillCircle(p.colors.text,marker,y,3.5f*u);
    p.label(.48f-(half+10*u)/p.bounds.W(),"1",p.colors.accent);
    p.label(.48f+(half+(wave.ringActive ? 16 : 10)*u)/p.bounds.W(),wave.ringActive ? "1\xc3\x97" "2" : "2",ink);
}

void oscillatorSources(const Plot& p,const OscillatorPreview::Values& values,const OscillatorPreview& wave)
{
    const float u=p.unit;
    const bool compact=p.bounds.H()<90*u;
    const float lane=std::clamp(p.bounds.W()*.18f,48*u,86*u);
    const float gap=lane*.4f;
    auto pair=p,sub=p;
    if(compact)
    {
        // In a shallow window the Sub sketch fits beside the main pair.
        const float width=(p.bounds.W()-lane-gap)/2.65f;
        sub.bounds.L=p.bounds.R-.65f*width;
        pair.bounds.R=sub.bounds.L-gap;
    }
    else
    {
        // Give the two linked sources the same scale, with a smaller Sub
        // strip centered under both. Its label sits alongside the trace.
        const float height=p.bounds.H()*.30f;
        const float width=std::min(174*u,p.bounds.W()*.43f);
        sub.bounds.B+=7*u;
        sub.bounds.T=sub.bounds.B-height;
        sub.bounds.L=p.bounds.MW()-width/2+20*u;
        sub.bounds.R=sub.bounds.L+width;
        pair.bounds.B=sub.bounds.T-12*u;
    }
    auto first=pair,second=pair,links=pair;
    first.bounds.R=links.bounds.L=pair.bounds.MW()-lane/2;
    second.bounds.L=links.bounds.R=pair.bounds.MW()+lane/2;
    const auto plus=[&](float x,float y) {
        p.g.DrawLine(p.colors.muted,x-5*u,y,x+5*u,y,nullptr,1.6f*u);
        p.g.DrawLine(p.colors.muted,x,y-5*u,x,y+5*u,nullptr,1.6f*u);
    };
    if(wave.fmActive || wave.syncActive || wave.ringActive) oscillatorLinks(links,wave);
    else if(wave.sourceActive[0] && wave.sourceActive[1]) plus(links.bounds.MW(),links.bounds.MH());
    if(wave.sourceActive[2]) plus(sub.bounds.L-(compact ? gap/2 : 46*u),sub.bounds.MH());

    const auto sketch=[&](Plot part,int i,const char* name,IColor color) {
        // Keep the two-cycle trace endpoints on the grid edges at any zoom.
        part.bounds=p.g.GetPixelSnapped(part.bounds);
        const auto title=wave.sourceActive[i] ? color : p.colors.muted;
        if(i==2 && !compact)
        {
            const float x=part.bounds.L-22*u,y=part.bounds.MH();
            p.g.DrawText(IText(12*u,title,"Synth1XUIBold"),name,IRECT(x-16*u,y-9*u,x+16*u,y+9*u));
        }
        else part.label(.5f,name,title,true);
        part.grid(8);
        const auto ink=wave.sourceActive[i] ? color : p.colors.muted.WithOpacity(.55f);
        part.trace(ink,[&](float x) {
            const float phase=std::min(2*x,std::nextafter(2.f,0.f));
            return .5f+.46f*wavePreview(OscillatorPreview::parameters[i],int(values[i]),phase,values[3]);
        });
    };
    sketch(first,0,"OSC 1",p.colors.accent);
    sketch(second,1,"OSC 2",p.colors.displayText);
    sketch(sub,2,"SUB",p.colors.accent);
}

void oscillators(const Plot& p,OscillatorPreview::Values values)
{
    const OscillatorPreview wave(values);
    const float u=p.unit;
    const float x=p.x(.45f),y=p.bounds.MH();
    auto sources=p,mix=p;
    sources.bounds.R=x-10*u;
    mix.bounds.L=x+10*u;
    oscillatorSources(sources.framed(12),values,wave);
    p.g.FillTriangle(p.colors.displayText,x-3*u,y-6*u,x-3*u,y+6*u,x+4*u,y);
    oscillatorMix(mix.framed(),wave);
}

template<bool Amplifier>
void envelope(const Plot& p,std::array<float,4> values)
{
    const auto [a,d,s,r]=values;
    const EnvelopePreview env(Amplifier,a,d,s,r);
    const auto ink=Amplifier ? p.colors.displayText : p.colors.accent;
    p.grid(20);
    p.label(env.keyOff,"KEY OFF",p.colors.muted,true);
    for(const float u:{env.peak,env.settled,env.keyOff,env.end})
        p.g.DrawDottedLine(ink.WithOpacity(u==env.keyOff ? .8f : .36f),p.x(u),p.bounds.T,p.x(u),p.bounds.B,
                           nullptr,p.unit,3*p.unit);
    p.label(env.peak*.5f,"A",ink);
    p.label((env.peak+env.settled)*.5f,"D",ink);
    p.label((env.settled+env.keyOff)*.5f,"S",ink);
    p.label((env.keyOff+env.end)*.5f,"R",ink);
    p.trace(ink,[&](float u) {return env.level(u);},0.f,env.end);
    p.handle(env.peak,1,ink);
    p.handle(env.settled,env.hold,ink);
    p.handle(env.keyOff,env.hold,ink);
    p.handle(env.end,0,ink);
}

void filterResponse(const Plot& p,int mode,float cutoff,float resonance,float depth)
{
    const FilterSweep sweep(cutoff,depth);
    // Logarithmic frequency axis, -54 to +18 dB with a guide at 0 dB.
    const double span=std::log(20000./15.);
    const auto position=FilterSweep::position;
    p.grid(12,3);
    p.label(position(20),"20",p.colors.muted);
    p.label(position(200),"200",p.colors.muted);
    p.label(position(2000),"2k",p.colors.muted);
    p.label(1,"20k",p.colors.muted);

    const auto curve=[&](float index,IColor color,bool peak) {
        const double hz=FilterSweep::hertz(index);
        const auto text=(peak ? "ENV " : "CUT ")+(hz<1000. ? editorDecimal(hz,0," Hz")
                                                         : editorDecimal(hz/1000.,2," kHz"));
        p.label(peak ? .75f : .25f,text.c_str(),color,true);
        if(peak && sweep.peak==sweep.base) return;

        const FilterPreview response(mode,index,resonance);
        const auto level=[&](double frequency) {
            return std::clamp(.75f+float(response.decibels(frequency))/72.f,0.f,1.f);
        };
        const float u=position(hz);
        p.g.DrawDottedLine(color.WithOpacity(.7f),p.x(u),p.bounds.T,p.x(u),p.bounds.B,nullptr,p.unit,3*p.unit);
        const auto sample=[&](float x) {return level(15.*std::exp(x*span));};
        if(peak) p.trace(color.WithOpacity(.8f),sample,std::nullopt);
        else p.trace(color,sample,0.f);
        p.handle(u,level(hz),color);
    };
    curve(sweep.peak,p.colors.accent,true);
    curve(sweep.base,p.colors.pointer,false);
}

void filter(const Plot& p,std::array<float,8> values)
{
    const auto [type,cutoff,resonance,depth,a,d,s,r]=values;
    auto adsr=p;
    auto response=p;
    response.bounds=splitFilter(adsr.bounds,p.unit);
    if(response.bounds.W()>0)
        filterResponse(response,int(type),cutoff,resonance,depth);
    envelope<false>(adsr,{a,d,s,r});
}

template<int Wave>
void lfo(const Plot& p,std::array<float,5> values)
{
    const auto [enabled,shape,rate,amount,tempo]=values;
    const LfoRateDisplay clock(rate,tempo!=0);
    const auto ink=Wave==42 ? p.colors.accent : p.colors.displayText;
    // Show the complete shape behind the amount-scaled trace. Compress the
    // rate range for legibility, without implying a time or tempo scale.
    const float cycles=clock.cycles+((shape==3 || shape==4) ? 4.f : 0.f);
    const auto sample=[&](float u) {return .46f*wavePreview(Wave,int(shape),u*cycles);};
    p.grid();
    p.label(.5f,((tempo ? "SYNC  " : "RATE  ")+clock.value).c_str(),p.colors.muted,true);
    if(amount<127)
        p.trace(p.colors.muted.WithOpacity(.42f),[&](float u){return .5f+sample(u);});
    p.trace(enabled ? ink : p.colors.muted,[&](float u){return .5f+sample(u)*amount/127.f;});
}

void voice(const Plot& p,std::array<float,3> values)
{
    const auto [mode,polyphony,glide]=values;
    const auto ink=p.colors.accent;
    p.grid();
    // Three overlapping key presses illustrate voice allocation. The mono
    // and legato examples share pitch motion but differ in retriggering.
    constexpr float notes[]{.15f,.85f,.55f};
    for(int i=0;i<3;++i)
    {
        const float start=i/3.f;
        const float pitch=notes[i];
        if(mode==0)
        {
            const float length=(polyphony==0 ? 3 : std::min(3.f,polyphony))/3.f;
            p.g.FillRoundRect(ink,IRECT(p.x(start),p.y(pitch)-4*p.unit,
                              p.x(std::min(start+length,1.f))-2*p.unit,p.y(pitch)+4*p.unit),3*p.unit);
            continue;
        }
        const float slide=glide/(127.f*3.f);
        p.g.PathClear();
        if(i)
        {
            p.g.PathMoveTo(p.x(start),p.y(notes[i-1]));
            for(int j=1;j<=32;++j)
            {
                const float t=j/32.f;
                const float v=pitch+(notes[i-1]-pitch)*(1-t)*std::exp(-4*t);
                p.g.PathLineTo(p.x(start+t*slide),p.y(v));
            }
        }
        else p.g.PathMoveTo(p.x(start),p.y(pitch));
        p.g.PathLineTo(p.x((i+1)/3.f),p.y(pitch));
        p.g.PathStroke(ink,2*p.unit);
        if(i==0 || mode==1) p.dot(start,i ? notes[i-1] : pitch,ink);
    }
}

void unison(const Plot& p,std::array<float,5> values)
{
    const auto [enabled,count,detune,spread,pitch]=values;
    const auto voices=unisonPreview(int(count),detune,spread,int(pitch));
    const auto ink=enabled ? p.colors.displayText : p.colors.muted;
    p.grid(12);
    p.label(0,"L",ink);
    p.label(.5f,"CENTER",ink);
    p.label(1,"R",ink);
    p.label(.5f,"PITCH",p.colors.muted,true);
    for(int i=0;i<voices.count;++i)
    {
        const float u=.5f+.5f*voices.pan[i],v=.5f+.5f*voices.cents[i]/voices.extent;
        p.g.DrawLine(ink.WithOpacity(.5f),p.x(u),p.y(.5f),p.x(u),p.y(v),nullptr,2*p.unit);
        p.dot(u,v,ink);
    }
}

void arpeggiator(const Plot& p,std::array<float,4> values)
{
    const auto [enabled,pattern,range,gate]=values;
    const auto arp=arpeggiatorPreview(int(pattern),int(range),gate);
    const auto ink=enabled ? p.colors.accent : p.colors.muted;
    p.grid(arp.count);
    p.label(.5f,"C   E   G",p.colors.muted,true);
    for(int i=0;i<arp.count && arp.gate>0;++i)
    {
        const float y=p.y(.08f+.84f*arp.level[i]);
        const float left=p.x(float(i)/arp.count);
        const float right=std::max(left+p.unit,p.x((i+arp.gate)/arp.count)-p.unit);
        p.g.FillRoundRect(ink,IRECT(left,y-3*p.unit,right,y+3*p.unit),p.unit);
    }
}

void frequencyLabels(const Plot& p)
{
    p.label(0,"20",p.colors.muted);
    p.label(1.f/3,"200",p.colors.muted);
    p.label(2.f/3,"2k",p.colors.muted);
    p.label(1,"20k",p.colors.muted);
}

void effect(const Plot& p,std::array<float,5> values)
{
    const auto [enabled,type,first,second,third]=values;
    const auto ink=enabled ? p.colors.accent : p.colors.muted;
    const auto reference=enabled ? p.colors.displayText : p.colors.muted;
    if(type>=6)
    {
        const PhaserPreview phaser(int(type),first,second,third);
        p.grid(12,3);
        frequencyLabels(p);
        p.label(.08f,"SWEEP LOW",ink,true);
        p.label(.5f,editorDecimal(phaser.rateHz,2," Hz").c_str(),p.colors.muted,true);
        p.label(.92f,"SWEEP HIGH",reference,true);
        const auto level=[&](float u,bool upper) {
            const auto hz=20.*std::pow(1000.,u);
            return std::clamp(.75f+float(phaser.decibels(hz,upper))/48.f,0.f,1.f);
        };
        if(first>0) p.trace(reference,[&](float u){return level(u,true);},std::nullopt);
        p.trace(ink,[&](float u){return level(u,false);},0.f);
        return;
    }

    const EffectWaveform wave(int(type),first,second,third);
    const float scale=.46f/std::max(.25f,wave.peak);
    const auto output=wave.peak>0 ? "OUT "+editorDecimal(20.*std::log10(wave.peak),1," dB") : "OUT SILENT";
    p.grid(12);
    p.label(.1f,"IN -12.0 dB",reference,true);
    p.label(.9f,output.c_str(),ink,true);
    if(type==3 && p.bounds.W()>340*p.unit)
    {
        constexpr auto mode=EditorValueMode::decimator;
        const auto settings=editorValueDisplay(79,first,mode)+"  /  "+editorValueDisplay(80,second,mode);
        p.label(.5f,settings.c_str(),p.colors.muted,true);
    }
    p.label(.03f,"0 ms",p.colors.muted);
    p.label(.96f,"10.7 ms",p.colors.muted);
    p.trace(reference.WithOpacity(.7f),[&](float u){return .5f+wave.input[int(u*wave.steps)]*scale;},std::nullopt);
    p.trace(ink,[&](float u){return .5f+wave.output[int(u*wave.steps)]*scale;});
}

void chorus(const Plot& p,std::array<float,7> values)
{
    const auto [enabled,type,time,depth,rate,feedback,level]=values;
    const ChorusPreview taps(int(type),time,depth,rate,feedback,level);
    const auto left=enabled ? p.colors.accent : p.colors.muted;
    const auto right=enabled ? p.colors.displayText : p.colors.muted;
    p.grid();
    if(taps.voices==1) p.label(.05f,"L + R",left,true);
    else
    {
        p.label(.02f,"L",left,true);
        p.label(.09f,"R",right,true);
    }
    const auto range=editorDecimal(taps.delayMs-taps.excursionMs,2)+" - "+
                     editorDecimal(taps.delayMs+taps.excursionMs,2," ms");
    p.label(.5f,range.c_str(),p.colors.muted,true);
    p.label(.91f,editorDecimal(taps.rateHz,2," Hz").c_str(),p.colors.muted,true);

    // Compress the rate and zoom in on shallow sweeps. The readouts
    // above the graph give the range and modulation frequency.
    const float cycles=1.f+rate/32.f;
    const float span=.2f*taps.delayMs+.8f*taps.excursionMs;
    for(int tap=taps.voices-1;tap>=0;--tap)
    {
        const auto color=tap%2 ? right : left;
        p.trace(tap<2 ? color : color.WithOpacity(.45f),[&](float u) {
            return .5f+.46f*(taps.tapMs(tap,u*cycles)-taps.delayMs)/span;
        },std::nullopt);
    }
    const auto bar=[&](float a,float b,float zero,float value,IColor color) {
        const float y=p.bounds.B+10*p.unit;
        p.g.DrawLine(p.colors.text.WithOpacity(.16f),p.x(a),y,p.x(b),y,nullptr,3*p.unit);
        p.g.DrawLine(color,p.x(zero),y,p.x(value),y,nullptr,3*p.unit);
    };
    p.label(.02f,"FB",p.colors.muted);
    bar(.08f,.46f,.27f,.27f+.19f*taps.feedbackGain,left);
    p.label(.58f,"LEVEL",p.colors.muted);
    bar(.68f,1,.68f,.68f+.32f*taps.wet,right);
}

void delay(const Plot& p,std::array<float,6> values)
{
    const auto [enabled,type,feedback,mix,time,spread]=values;
    const auto left=enabled ? p.colors.accent : p.colors.muted;
    const auto right=enabled ? p.colors.displayText : p.colors.muted;
    p.grid();
    p.label(0,"L",left,true);
    p.label(0,"R",right);
    for(const auto& tap:delayPreview(int(type),feedback,mix,time,spread))
    {
        if(tap.level<=0) break;
        const float h=p.bounds.H()*.5f*std::sqrt(tap.level);
        p.g.DrawLine(left,p.x(tap.left),p.y(.5f),p.x(tap.left),p.y(.5f)-h,nullptr,4*p.unit);
        p.g.DrawLine(right,p.x(tap.right),p.y(.5f),p.x(tap.right),p.y(.5f)+h,nullptr,4*p.unit);
    }
}

void equalizer(const Plot& p,std::array<float,4> values)
{
    const auto [frequency,level,q,tone]=values;
    const EqualizerPreview eq(frequency,level,q,tone,p.sampleRate);
    // Leave the area above Nyquist empty on the shared 20 Hz to 20 kHz axis.
    const float end=std::clamp(std::log10(p.sampleRate/40.f)/3.f,0.f,1.f);
    p.grid(12);
    p.label(.5f,editorDecimal(p.sampleRate/1000.,p.sampleRate%1000 ? 1 : 0," kHz").c_str(),p.colors.muted,true);
    p.trace(p.colors.displayText,[&](float u){return std::clamp(.5f+eq.decibels(u)/60.f,0.f,1.f);},.5f,end);
    frequencyLabels(p);
}
}

PreviewHandle previewHandleAt(IGraphics& g,float x,float y)
{
    const float unit=plotUnit(g);
    const auto envelopeAt=[&](IRECT bounds,bool amp,std::array<float,4> values) {
        const auto [a,d,s,r]=values;
        return PreviewHandle::envelope(amp,EnvelopePreview(amp,a,d,s,r),bounds.W(),bounds.H(),
                                       x-bounds.L,bounds.B-y,18*unit);
    };
    const auto visible=[&](IControl* control) {
        return control && !control->IsHidden() && control->GetRECT().Contains(x,y);
    };
    if(auto* control=g.GetControlWithTag(previewTag+1); visible(control))
    {
        auto adsr=plotBounds(control->GetRECT().GetPadded(-1.f),unit);
        const auto response=splitFilter(adsr,unit);
        const auto values=control->As<SectionPreview<8>>()->dials();
        if(response.W()>0 && x<=response.R+14*unit)
            return PreviewHandle::response(FilterSweep(values[1],values[3]),response.W(),response.H(),
                                           x-response.L,response.B-y,unit);
        return envelopeAt(adsr,false,{values[4],values[5],values[6],values[7]});
    }
    if(auto* control=g.GetControlWithTag(previewTag+2); visible(control))
        return envelopeAt(plotBounds(control->GetRECT().GetPadded(-1.f),unit),
                          true,control->As<SectionPreview<4>>()->dials());
    return {};
}

void attachSectionPreviews(IGraphics& g,const std::atomic<int>& outputRate)
{
    // Panel indices follow editorPanels(). Each renderer receives just its
    // source dials, in the order specified here.
    using OscillatorDisplay=SectionPreview<OscillatorPreview::parameters.size(),PreviewFrame::custom>;
    g.AttachControl(new OscillatorDisplay(OscillatorPreview::parameters,oscillators),previewTag);
    g.AttachControl(new SectionPreview<8>({14,19,20,21,15,16,17,18},filter),previewTag+1);
    g.AttachControl(new SectionPreview<4>({25,26,27,28},envelope<true>),previewTag+2);
    g.AttachControl(new SectionPreview<5>({57,42,43,44,67},lfo<42>),previewTag+3);
    g.AttachControl(new SectionPreview<5>({58,47,48,49,69},lfo<47>),previewTag+4);
    g.AttachControl(new SectionPreview<3>({38,94,39},voice),previewTag+5);
    g.AttachControl(new SectionPreview<5>({73,93,75,84,85},unison),previewTag+6);
    g.AttachControl(new SectionPreview<4>({59,31,32,34},arpeggiator),previewTag+7);
    g.AttachControl(new SectionPreview<5>({77,78,79,80,81},effect),previewTag+8);
    g.AttachControl(new SectionPreview<7>({66,64,52,53,54,55,56},chorus),previewTag+9);
    g.AttachControl(new SectionPreview<6>({65,82,36,37,35,83},delay),previewTag+10);
    g.AttachControl(new SectionPreview<4>({61,62,63,60},equalizer,&outputRate),previewTag+11);
}
}
