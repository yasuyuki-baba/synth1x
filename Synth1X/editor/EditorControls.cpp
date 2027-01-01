#include "editor/EditorLibraryScroll.h"
#include "editor/MobileEditorLayout.h"
#include "../Synth1X.h"
#include "EditorControls.h"
#include "EditorControlTags.h"
#include "EditorStyle.h"
#include "SynthTabsControl.h"
#include "editor/EditorInteraction.h"
#include "editor/EditorValueDisplay.h"
#include "editor/EditorTextFit.h"
#include "editor/EditorLibraryColumns.h"
#include "editor/EditorDisplayScale.h"
#include <algorithm>
#include <cmath>
#include <utility>

namespace synth1x::editor::native
{
ActionButtonControl::ActionButtonControl(const IRECT& bounds, IActionFunction action,
                                         const char* label, const IVStyle& style)
    : IVButtonControl(bounds, [action=std::move(action)](IControl* caller) {
        // The base button sets its value to 1 on mouse-down and clears it only
        // at animation completion. A custom action must retain that lifecycle,
        // including when it opens a menu/dialog and no mouse-up reaches us.
        DefaultClickActionFunc(caller);
        if(action)action(caller);
    },label,style)
{
}

void LibraryInputControl::beginInput(const IRECT& bounds, const char* initial, int limit,
                                     std::function<void(const char*)> onSubmit)
{
    submit = std::move(onSubmit);
    SetTextEntryLength(limit);
    GetUI()->CreateTextEntry(*this, IText(Typography::input, COLOR_BLACK, "Synth1XUI", EAlign::Near),
                             bounds, initial);
}

void FilterButtonControl::setLabel(const std::string& value)
{
    fullLabel=value;
    OnResize();
}

void FilterButtonControl::OnResize()
{
    ActionButtonControl::OnResize();
    if(fullLabel.empty())return;
    const auto measure=[&](std::string_view text) {
        IRECT bounds;const std::string copy(text);
        GetUI()->MeasureText(mStyle.labelText,copy.c_str(),bounds);
        return bounds.W();
    };
    SetLabelStr(editorFitText(fullLabel,mRECT.W()-24.f,measure,GetTag()==bankFilterTag).c_str());
}

void PresetDisplayControl::setDisplay(const synth1x::editor::EditorPresetDisplay& value)
{
    display=value;
    refreshDisplay();
}

void PresetDisplayControl::setTitle(std::string_view name,bool modified)
{
    display.setTitle(name,modified);
    refreshDisplay();
}

void PresetDisplayControl::refreshDisplay()
{
    SetTooltip(display.tooltip().c_str());
    SetDirty(false);
}

void PresetDisplayControl::Draw(IGraphics& g)
{
    const auto appearance=controlAppearance(*this);
    ActionButtonControl::Draw(g);
    const auto title=IText(Typography::patchTitle,appearance.displayText,"Synth1XMono",EAlign::Near);
    const auto fitted=[&](const IText& style,const std::string& value,const IRECT& bounds,bool keepEnd=false) {
        const auto measure=[&](std::string_view text) {
            IRECT measured;const std::string copy(text);g.MeasureText(style,copy.c_str(),measured);return measured.W();
        };
        const auto label=synth1x::editor::editorFitText(value,bounds.W(),measure,keepEnd);
        g.DrawText(style,label.c_str(),bounds);
    };
    if(display.detail.empty() && display.tags.empty()) {
        fitted(title,display.title,IRECT(mRECT.L+10,mRECT.T,mRECT.R-10,mRECT.B));
        return;
    }
    fitted(title,display.title,IRECT(mRECT.L+10,mRECT.T+2,mRECT.R-10,mRECT.T+26));
    const auto detailText=IText(Typography::label,appearance.muted,"Synth1XUI",EAlign::Near);
    if(!display.detail.empty())
        fitted(detailText,display.detail,IRECT(mRECT.L+10,mRECT.T+26,mRECT.R-10,
            display.tags.empty() ? mRECT.B-2 : mRECT.T+42),true);
    float x=mRECT.L+10;
    const float y=display.detail.empty() ? mRECT.T+26 : mRECT.T+42;
    for(const auto& tag:display.tags) {
        const auto style=detailText.WithFGColor(tag.automatic ? appearance.muted : appearance.text);
        IRECT measured;g.MeasureText(style,tag.text.c_str(),measured);
        const float width=measured.W()+10;
        if(x+width>mRECT.R-10) {
            fitted(style,"...",IRECT(x,y,mRECT.R-10,mRECT.B-2));break;
        }
        g.DrawText(style,tag.text.c_str(),IRECT(x,y,x+width,mRECT.B-2));x+=width;
    }
}

void PaletteTextControl::Draw(IGraphics& g) {
    const auto appearance=controlAppearance(*this,group);
    mText=mText.WithFGColor(role==PaletteRole::muted ? appearance.muted : appearance.text);
    ITextControl::Draw(g);
}

BackgroundControl::BackgroundControl(const IRECT& bounds) : IPanelControl(bounds,COLOR_BLACK) {}

void beginEditorBackground(IGraphics& graphics)
{
#if defined(OS_LINUX) && defined(IGRAPHICS_NANOVG) && defined(IGRAPHICS_GL3)
    // The pinned X11 backend collects dirty rectangles but never clears the
    // control flags. The background is first, after those rectangles are fixed.
    // Without a retained framebuffer NanoVG still needs full redraws.
    GLint framebuffer=0;
    glGetIntegerv(GL_FRAMEBUFFER_BINDING,&framebuffer);
    if(framebuffer) graphics.SetAllControlsClean();
#else
    (void)graphics;
#endif
}

void BackgroundControl::Draw(IGraphics& g) {
    beginEditorBackground(g);
    auto surface=controlAppearance(*this).background;surface.A=255;
    g.FillRect(surface,mRECT);
    const auto* owner=dynamic_cast<PaletteOwner*>(GetDelegate());
    const auto next=owner ? owner->currentPalette().backgroundImage : nullptr;
    if(next!=image) {
        image=next;bitmap=IBitmap{};
        if(image) {
            // Content-based names let the SDK reuse a bitmap after Cancel/reselect.
            std::uint64_t hash=14695981039346656037ull;
            for(auto byte:image->bytes){hash^=byte;hash*=1099511628211ull;}
            const auto name="synth1x-background-"+std::to_string(hash)+"-"+std::to_string(image->bytes.size())+
                (image->bytes[0]==137 ? ".png" : ".jpg");
            bitmap=g.LoadBitmap(name.c_str(),image->bytes.data(),static_cast<int>(image->bytes.size()),1,false,1);
        }
    }
    if(bitmap.IsValid() && bitmap.W()>0 && bitmap.H()>0) {
        const IRECT imageBounds(mRECT.L,HeaderControl::height,mRECT.R,mRECT.B);
        const auto scale=std::max(imageBounds.W()/bitmap.W(),imageBounds.H()/bitmap.H());
        const auto w=bitmap.W()*scale,h=bitmap.H()*scale;
        g.PathClipRegion(imageBounds);
        g.DrawFittedBitmap(bitmap,IRECT(imageBounds.MW()-w/2,imageBounds.MH()-h/2,imageBounds.MW()+w/2,imageBounds.MH()+h/2));
        g.PathClipRegion();
    }
}

void BackgroundControl::OnResize() {
    if(auto* graphics=GetUI())mRECT=mTargetRECT=graphics->GetBounds();
    IPanelControl::OnResize();
}

HeaderControl::HeaderControl() : IControl(IRECT(0,0,1280,height)) { mIgnoreMouse=true; }

void HeaderControl::Draw(IGraphics& g) {
    const auto appearance=controlAppearance(*this);
    g.FillRect(appearance.header,mRECT);
    g.FillRect(appearance.headerEdge,IRECT(0,0,mRECT.R,4));
    g.DrawLine(appearance.headerEdge,0,height-1,mRECT.R,height-1);
}

LogoControl::LogoControl(IActionFunction showAbout)
    : IControl(rect(editorLogoBounds),std::move(showAbout))
{
    SetTooltip("About " PLUG_NAME);
}

void LogoControl::Draw(IGraphics& g)
{
    const auto ink=controlAppearance(*this).text;
    g.DrawText(IText(29.f,ink,"Synth1XUIBold",EAlign::Near),PLUG_NAME,mRECT.GetFromTop(49));
    g.DrawText(IText(11.f,ink,"Synth1XUI",EAlign::Near),"VIRTUAL ANALOG SYNTHESIZER",mRECT.GetFromBottom(16));
}

void LogoControl::OnMouseOver(float x,float y,const IMouseMod& mod)
{
    IControl::OnMouseOver(x,y,mod);
    GetUI()->SetMouseCursor(ECursor::HAND);
}

void LogoControl::OnMouseOut()
{
    if(GetMouseIsOver())GetUI()->SetMouseCursor();
    IControl::OnMouseOut();
}

namespace {
const IColor lfoColor{255,110,205,234};

const SynthTabsControl* activeSynthTabs(const IGraphics& graphics)
{
    auto* control=graphics.GetControlWithTag(synthTabsTag);
    auto* tabs=control ? control->As<SynthTabsControl>() : nullptr;
    return tabs && tabs->tabbed() && tabs->layoutScale()>0 ? tabs : nullptr;
}

float fittedSize(IGraphics& g,const IText& text,const char* label,float width)
{
    IRECT measured;
    g.MeasureText(text,label,measured);
    return text.mSize*std::min(1.f,width/std::max(1.f,measured.W()));
}
}

SectionControl::SectionControl(const synth1x::editor::EditorPanel& section)
    : IControl(rect(section.bounds)), section(section) { mIgnoreMouse=true; }

void SectionControl::setHeading(int height,bool detail,float scale)
{
    focused=detail;
    headingHeight=float(height);
    headingFont=detail ? std::min(height*.72f,16.f/scale) : std::min(height*.55f,Typography::heading);
}

void SectionControl::setModulationLegend(bool envelope,bool lfo)
{
    if(showEnvelope==envelope && showLfo==lfo) return;
    showEnvelope=envelope;
    showLfo=lfo;
    SetDirty(false);
}

void SectionControl::Draw(IGraphics& g) {
    const auto appearance=controlAppearance(*this,section.title);
    const auto surface=appearance.panel;
    g.FillRoundRect(surface,mRECT,3.f);
    g.DrawRoundRect(appearance.border,mRECT,3.f,nullptr,0.5f);
    const float height=headingHeight;
    const auto heading=IRECT(mRECT.L+12,mRECT.T+height*.25f,mRECT.R-10,mRECT.T+height*.8125f);
    g.DrawText(IText(headingFont,appearance.heading,"Synth1XUIBold",EAlign::Near),section.title,heading);
    if((showEnvelope || showLfo) && heading.W()>headingFont*15.f)
    {
        const float size=headingFont*.85f;
        float right=heading.R;
        const auto key=[&](const char* text,IColor ink) {
            const auto bounds=IRECT(right-size*2.3f,heading.T,right,heading.B);
            g.DrawText(IText(size,ink,"Synth1XUIBold",EAlign::Far),text,bounds);
            g.DrawLine(ink,bounds.L-size*1.4f,bounds.MH(),bounds.L-size*.25f,bounds.MH(),nullptr,size*.19f);
            right-=size*4.8f;
        };
        if(showLfo) key("LFO",lfoColor);
        if(showEnvelope) key("ENV",appearance.accent);
    }
    g.DrawLine(appearance.border,heading.L,mRECT.T+height-2,heading.R,mRECT.T+height-2,nullptr,0.5f);
    if(focused) return; // Overview decorations follow the original cell arrangement.
#ifdef OS_IOS
    if(std::string_view(section.title)=="MIDI") {
        const auto midi=mobileMidiLayout({int(mRECT.L),int(mRECT.T),int(mRECT.W()),int(mRECT.H())});
        for(const auto& divider:midi.dividers)g.FillRect(appearance.border,rect(divider));
        return;
    }
#endif
    const auto local=[&](EditorBounds item) {
        return rect(mapEditorBounds(item,section.bounds,{int(mRECT.L),int(mRECT.T),int(mRECT.W()),int(mRECT.H())}));
    };
    for(const auto& group:synth1x::editor::editorPanelGroups(section)) {
        g.FillRoundRect(appearance.groupPanel,local(group),3.f);
        g.DrawRoundRect(appearance.border,local(group),3.f,nullptr,0.5f);
    }
    for(auto divider:synth1x::editor::editorPanelDividers(section)) {
        // In All the dials are centered in each cell, including their readouts.
        if(std::string_view(section.title)=="AMPLIFIER" && activeSynthTabs(g))
            divider.y=editorControlBounds(section,4).y;
        g.FillRect(appearance.border,local(divider));
    }
}

PanelKnobControl::PanelKnobControl(const IRECT& bounds,int parameter,const char* label,const IVStyle& style)
    : IVKnobControl(bounds,parameter,label,style.WithColor(kBG,COLOR_TRANSPARENT)
        .WithLabelText(style.labelText.WithSize(Typography::label))
        .WithValueText(style.valueText.WithSize(Typography::value)),true,false) {
#ifdef OS_IOS
    // Header and MIDI knobs also use the entire touch target on iOS.
    tabbed=true;
#endif
    mTrackToHandleDistance=2.5f;
    SetTooltip("Drag to adjust. Click value to edit the original source number.");
}

void PanelKnobControl::OnMouseDblClick(float x,float y,const IMouseMod& mod) {
    if (const auto source=editorKnobDoubleClickSource(GetParamIdx()))
        SetValueFromUserInput(GetParam()->ToNormalized(*source));
    else
        IVKnobControl::OnMouseDblClick(x,y,mod);
}

void PanelKnobControl::resizeSynthKnob(IGraphics& g,float scale,bool detail)
{
    // Short landscape cells have room beside the dial for both text lines.
    const bool side=detail && mRECT.H()*scale<66.f && mRECT.W()>mRECT.H()*1.5f;
    const float font=std::min(mRECT.H()*(side ? .3f : .21f),detail ? 16.f/scale : Typography::label);
    if(side)
    {
        const float diameter=std::min(mRECT.H()*.8f,mRECT.W()*.36f);
        mWidgetBounds=mRECT.GetFromLeft(diameter+mRECT.W()*.08f).GetCentredInside(diameter,diameter);
        const float left=mWidgetBounds.R+std::min(8.f/scale,mRECT.W()*.06f);
        mLabelBounds=IRECT(left,mRECT.MH()-font*1.25f,mRECT.R,mRECT.MH());
        mValueBounds=IRECT(left,mRECT.MH(),mRECT.R,mRECT.MH()+font*1.25f);
    }
    else
    {
        const float limit=detail ? (GetParamIdx()==19 ? 100.f : 76.f)/scale :
            float(editorKnobDiameter(GetParamIdx(),int(mRECT.H())));
        const float diameter=std::min({mRECT.W()*.78f,mRECT.H()-font*2.55f,limit});
        mWidgetBounds=mRECT.GetCentredInside(diameter,diameter);
        mLabelBounds=IRECT(mRECT.L,mWidgetBounds.T-font*1.25f,mRECT.R,mWidgetBounds.T);
        mValueBounds=IRECT(mRECT.L,mWidgetBounds.B,mRECT.R,mWidgetBounds.B+font*1.22f);
    }
    const float label=fittedSize(g,mStyle.labelText.WithSize(font),GetLabelStr(),mLabelBounds.W()-4);
    const auto align=side ? EAlign::Near : EAlign::Center;
    mStyle.labelText=mStyle.labelText.WithSize(label).WithAlign(align);
    mStyle.valueText=mStyle.valueText.WithSize(font*.94f).WithAlign(align);
    // IVKnobControl uses half the dial diameter as the drag length.
    SetGearing(std::max(4.f,260.f/(mWidgetBounds.W()*scale)));
}

void PanelKnobControl::OnResize() {
    IVKnobControl::OnResize();
    if((GetParamIdx()==50 || GetParamIdx()==51) && mRECT.H()>120) {
        // The mobile MIDI view reserves a larger cell for each sensitivity dial.
        mStyle.labelText=mStyle.labelText.WithSize(21.f);
        mStyle.valueText=mStyle.valueText.WithSize(21.f);
        mLabelBounds=IRECT(mRECT.L,mRECT.T,mRECT.R,mRECT.T+28);
        const float radius=(mRECT.H()-72)/2;
        mWidgetBounds=IRECT(mRECT.MW()-radius,mRECT.MH()-radius,mRECT.MW()+radius,mRECT.MH()+radius);
        mValueBounds=IRECT(mRECT.L,mRECT.B-28,mRECT.R,mRECT.B);
        return;
    }
    const int parameter=GetParamIdx();
    if(parameter!=50 && parameter!=51 && parameter!=editorPanControl.parameter &&
       parameter!=editorMasterVolumeControl.parameter && GetUI()) {
        if(const auto* tabs=activeSynthTabs(*GetUI())) {
            tabbed=true;
            resizeSynthKnob(*GetUI(),tabs->layoutScale(),tabs->focused());
            return;
        }
        if(tabbed) {
            tabbed=false;
            mStyle.labelText=mStyle.labelText.WithSize(Typography::label).WithAlign(EAlign::Center);
            mStyle.valueText=mStyle.valueText.WithSize(Typography::value).WithAlign(EAlign::Center);
            SetGearing(DEFAULT_GEARING);
        }
    }
    const float diameter=static_cast<float>(synth1x::editor::editorKnobDiameter(GetParamIdx(),static_cast<int>(mRECT.H())));
    mLabelBounds=IRECT(mRECT.L,mRECT.T,mRECT.R,mRECT.T+16);
    mWidgetBounds=IRECT(mRECT.MW()-diameter/2,mRECT.T+17,mRECT.MW()+diameter/2,mRECT.T+17+diameter);
    mValueBounds=IRECT(mRECT.L,mRECT.T+18+diameter,mRECT.R,mRECT.T+32+diameter);
}

void PanelKnobControl::DrawValue(IGraphics& g,bool mouseOver) {
    if (mouseOver && !IsDisabled()) g.FillRect(COLOR_TRANSLUCENT,mValueBounds);
    if (!mStyle.showValue) return;
    const auto value=editorValueDisplay(GetParamIdx(),GetParam()->FromNormalized(GetValue()),valueMode);
    const auto blend=GetBlend();
    auto text=mStyle.valueText;
    if(tabbed) text=text.WithSize(fittedSize(g,text,value.c_str(),mValueBounds.W()-4));
    g.DrawText(text,value.c_str(),mValueBounds,&blend);
}

void PanelKnobControl::DrawHandle(IGraphics& g,const IRECT& bounds) {
    const auto appearance=controlAppearance(*this);
    const auto blend=GetBlend();
    g.FillCircle(appearance.control,bounds.MW(),bounds.MH(),bounds.W()/2,&blend);
    g.DrawCircle(appearance.controlEdge,bounds.MW(),bounds.MH(),bounds.W()/2,&blend,1.f);
    g.DrawCircle(appearance.controlEdge,bounds.MW(),bounds.MH(),std::max(1.f,bounds.W()/2-2),&blend,0.5f);
}

void PanelKnobControl::DrawPointer(IGraphics& g,float angle,float cx,float cy,float radius) {
    const auto appearance=controlAppearance(*this);
    const auto blend=GetBlend();
    // Concentric ranges stay distinct when both sources move the same way.
    const float unit=1.f/std::min(1.f,g.GetDrawScale());
    const float thickness=std::min(mWidgetBounds.W()*.1f,std::clamp(radius*.11f,1.6f*unit,2.7f*unit));
    const float outer=(mWidgetBounds.W()-thickness)*.5f-.2f;
    const auto position=[&](float offset) {
        return std::clamp(angle+offset*(mAngle2-mAngle1),mAngle1,mAngle2);
    };
    if(modulation.hasLfo())
        g.DrawArc(lfoColor,cx,cy,outer,position(modulation.lfoLow),position(modulation.lfoHigh),&blend,thickness);
    if(modulation.hasEnvelope())
    {
        const float end=position(modulation.envelope);
        const float track=modulation.hasLfo() ? outer-thickness*1.5f : outer;
        g.DrawArc(appearance.accent,cx,cy,track,std::min(angle,end),std::max(angle,end),&blend,thickness);
    }
    g.DrawRadialLine(appearance.pointer,cx,cy,angle,radius*0.56f,radius*0.96f,&blend,1.8f);
}

void PanelKnobControl::DrawIndicatorTrack(IGraphics& g,float angle,float cx,float cy,float radius) {
    const auto appearance=controlAppearance(*this);
    const auto blend=GetBlend();
    g.DrawArc(appearance.track,cx,cy,radius,-135.f,135.f,&blend,1.f);
    g.DrawArc(appearance.pointer,cx,cy,radius,-135.f,angle,&blend,1.25f);
}

SourceChoiceControl::SourceChoiceControl(const IRECT& bounds,int parameter,const char* label,std::function<double()> sourceValue,std::function<void(int)> submitSource)
    : IControl(bounds,parameter), sourceValue(std::move(sourceValue)), submitSource(std::move(submitSource)), label(label), toggle(synth1x::editor::editorToggle(parameter)),
      choices(synth1x::editor::editorChoices(parameter)) {}

void SourceChoiceControl::Draw(IGraphics& g) {
    const auto appearance=controlAppearance(*this);
    const auto raw=sourceValue();
    const auto value=synth1x::editor::editorChoiceDisplay(toggle,raw,choices);
    const bool heading=synth1x::editor::editorGroupHeading(GetParamIdx());
    const bool midiChoice=GetParamIdx()==40 || (GetParamIdx()>=86 && GetParamIdx()<=89);
    const bool large=midiChoice && mRECT.H()>72;
    IText labelText(large ? 21.f : Typography::label,heading ? appearance.groupText : appearance.muted,
                    heading ? "Synth1XUIBold" : "Synth1XUI");
    float size=large ? 22.f : Typography::button;
    auto caption=IRECT(mRECT.L,mRECT.T,mRECT.R,mRECT.T+(large ? 28 : 16));
    auto box=IRECT(mRECT.L+4,mRECT.T+(large ? 36 : 20),mRECT.R-4,large ? mRECT.B-4 : std::min(mRECT.B-4,mRECT.T+48));
    if(const auto* tabs=activeSynthTabs(g); tabs && !midiChoice) {
        const float font=std::min(mRECT.H()*.27f,tabs->focused() ? 16.f/tabs->layoutScale() : Typography::label);
        size=font;
        labelText=labelText.WithSize(fittedSize(g,labelText.WithSize(font),label,mRECT.W()-4));
        const float y=mRECT.MH()-font*1.75f;
        caption=IRECT(mRECT.L,y,mRECT.R,y+font*1.25f);
        box=IRECT(mRECT.L+4,y+font*1.5f,mRECT.R-4,y+font*3.5f);
    }
    g.DrawText(labelText,label,caption);
    g.FillRoundRect(appearance.control,box,3.f);
    g.DrawRoundRect(appearance.controlEdge,box,3.f,nullptr,0.5f);
    const auto textColor=appearance.text;
    if (toggle)
        g.FillCircle(raw!=0 ? appearance.accent : appearance.track,box.L+8,box.MH(),2.f);
    const auto choiceText=IText(size,textColor,"Synth1XUI");
    const auto measure=[&](std::string_view text) {
        IRECT bounds;const std::string copy(text);g.MeasureText(choiceText,copy.c_str(),bounds);return bounds.W();
    };
    const auto display=value=="Random smooth" ? std::string("Rnd smooth") : value;
    const auto fitted=synth1x::editor::editorFitText(display,box.W()-(midiChoice ? 28.f : 10.f),measure);
    auto valueBounds=IRECT(box.L+3.f,box.T,box.R-3.f,box.B);
    if(midiChoice) {
        valueBounds.R-=20.f;
        g.FillTriangle(appearance.muted,box.R-15,box.MH()-2,box.R-7,box.MH()-2,box.R-11,box.MH()+3);
    }
    g.DrawText(choiceText,fitted.c_str(),valueBounds);
    auto tooltip=std::string(label)+": "+value;
    if(const auto* help=synth1x::editor::editorControlHelp(GetParamIdx()))tooltip=std::string(help)+" Current: "+value+".";
    SetTooltip(tooltip.c_str());
}

void SourceChoiceControl::OnMouseDown(float,float,const IMouseMod&) {
    if (toggle)
        SetValueFromUserInput(GetParam()->ToNormalized(synth1x::editor::editorToggledSourceValue(sourceValue())));
    else
    {
        menu.Clear();
        for(std::size_t i=0;i<choices.size();++i)
        {
            const auto& choice=choices[i];
            auto* target=&menu;
            if(choice.group)
            {
                target=nullptr;
                for(int item=0;item<menu.NItems();++item)
                    if(std::string(menu.GetItem(item)->GetText())==choice.group)
                        target=menu.GetItem(item)->GetSubmenu();
                if(!target) {
                    target=new IPopupMenu;
                    menu.AddItem(choice.group,target);
                }
            }
            const int flags=std::abs(sourceValue()-choice.value)<.001 ? IPopupMenu::Item::kChecked : 0;
            target->AddItem(new IPopupMenu::Item(choice.label,flags,static_cast<int>(i)));
        }
        GetUI()->CreatePopupMenu(*this,menu,mRECT);
    }
}

void SourceChoiceControl::OnPopupMenuSelection(IPopupMenu* selection,int) {
    if (!selection || !selection->GetChosenItem()) return;
    const int index=selection->GetChosenItem()->GetTag();
    if (const auto source=synth1x::editor::editorSelectedSourceValue(choices,index))
    {
        if(submitSource)submitSource(*source);
        else SetValueFromUserInput(GetParam()->ToNormalized(*source));
    }
}

CatalogListControl::CatalogListControl(const IRECT& bounds,const synth1x::host::PatchCatalog& catalog,
                   const std::string& selected,const std::string& keyboardSelection,
                   std::function<void(std::size_t)> load,
                   std::function<void(const std::string&,bool)> favorite,
                   std::function<void(IControl*,const std::string&,float,float)> assignProgram,
                   std::function<void(const std::string&)> bank,std::function<void(const std::string&)> tag,
                   std::function<void(double,std::size_t)> scroll,
                   std::function<void(std::vector<std::string>)> import)
    : IControl(bounds),catalog(catalog),selected(selected),keyboardSelection(keyboardSelection),load(std::move(load)),
      favorite(std::move(favorite)),assignProgram(std::move(assignProgram)),
      filterBank(std::move(bank)),filterTag(std::move(tag)),
      scroll(std::move(scroll)),import(std::move(import)) {
    SetTooltip("Click a sound name to audition, a bank to filter, or a tag to toggle its filter. Click + / - to favorite.");
}

void CatalogListControl::setVisibleRows(std::size_t count) {
    if(visibleRows==count)return;
    visibleRows=count;
    resetScrollGesture();
    setOffset(offset,true);
    // A resize may change the last possible offset. Leave pending restore
    // state alone until the first scan has actually supplied matches.
    if(!matches.empty())scroll(offset,matches.size());
}

void CatalogListControl::setResults(std::vector<std::size_t> results,double start) {
    const bool changed=matches!=results;
    if(changed)swipe.reset();
    matches=std::move(results);
    setOffset(start,changed);
}

void CatalogListControl::scrollTo(double start) {
    setOffset(start,false);
    scroll(offset,matches.size());
}

void CatalogListControl::setOffset(double start,bool reset) {
    start=synth1x::editor::editorLibraryScrollOffset(matches.size(),visibleRows,start);
    if(reset || draggingScroll || swipe) {
        OnEndAnimation();offset=drawOffset=start;
    } else if(start!=offset) {
        animationStart=drawOffset;offset=start;
        SetAnimation([this](IControl*) {
            const auto progress=std::min(GetAnimationProgress(),1.);
            const auto eased=1.-std::pow(1.-progress,3.);
            drawOffset=animationStart+(offset-animationStart)*eased;
            SetDirty(false);
            if(progress>=1.) { drawOffset=offset;OnEndAnimation(); }
        },100);
    }
    SetDirty(false);
}

std::vector<EditorLibraryTag> CatalogListControl::rowTags(const host::CatalogPatch& item) const {
    const auto appearance=controlAppearance(*this);
    return synth1x::editor::editorLibraryTags(item.tags,item.visibleAutomaticTags(),mRECT.W(),[&](std::string_view value) {
        IRECT measured;const std::string text(value);
        GetUI()->MeasureText(IText(Typography::label,appearance.text,"Synth1XUI",EAlign::Near),text.c_str(),measured);
        return measured.W();
    });
}
std::optional<std::size_t> CatalogListControl::rowAt(float y) const {
    return synth1x::editor::editorLibraryRow(y-mRECT.T,mRECT.H(),drawOffset,matches.size(),mRECT.H()/visibleRows);
}
EditorLibraryTarget CatalogListControl::targetAt(float x,const host::CatalogPatch& item) const {
    auto target=synth1x::editor::editorLibraryTarget(x-mRECT.L,mRECT.W(),rowTags(item));
    if(target.action==LibraryRowAction::bank && item.bankId.empty())return {};
    return target;
}

IRECT CatalogListControl::scrollTrack() const {
    return IRECT(mRECT.R-14,mRECT.T+3,mRECT.R-3,mRECT.B-3);
}

IRECT CatalogListControl::scrollThumb() const {
    const auto track=scrollTrack();
    const auto height=std::min(track.H(),std::max(24.f,track.H()*visibleRows/std::max<std::size_t>(matches.size(),1)));
    const auto limit=synth1x::editor::editorLibraryScrollLimit(matches.size(),visibleRows);
    const auto top=track.T+(limit>0 ? drawOffset/limit : 0.)*(track.H()-height);
    return IRECT(track.L,top,track.R,top+height);
}

void CatalogListControl::dragScroll(float y) {
    const auto track=scrollTrack(),thumb=scrollThumb();
    const auto travel=track.H()-thumb.H();
    if(travel<=0)return;
    scrollTo(std::clamp(static_cast<double>((y-track.T-scrollGrab)/travel),0.,1.)*
           synth1x::editor::editorLibraryScrollLimit(matches.size(),visibleRows));
}

void CatalogListControl::setEmptyMessage(const std::string& title,const std::string& detail) {
    if(emptyTitle==title && emptyDetail==detail)return;
    emptyTitle=title;emptyDetail=detail;SetDirty(false);
}

void CatalogListControl::Draw(IGraphics& g) {
    const auto appearance=controlAppearance(*this);
    g.FillRect(appearance.panel,mRECT);
    if(matches.empty()) {
        const bool large=mRECT.H()/visibleRows>=40;
        g.DrawText(IText(large ? 21.f : Typography::body,appearance.text,"Synth1XUI"),emptyTitle.c_str(),
            IRECT(mRECT.L+12,mRECT.MH()-25,mRECT.R-12,mRECT.MH()));
        g.DrawText(IText(large ? 17.f : Typography::label,appearance.muted,"Synth1XUI"),emptyDetail.c_str(),
            IRECT(mRECT.L+12,mRECT.MH()+3,mRECT.R-12,mRECT.MH()+28));
        return;
    }
    const float libraryRowHeight=mRECT.H()/visibleRows;
    const auto first=static_cast<std::size_t>(drawOffset);
    const auto columns=editorLibraryColumns(static_cast<int>(mRECT.W()));
    g.PathClipRegion(IRECT(mRECT.L,mRECT.T,mRECT.R-18,mRECT.B));
    for(std::size_t row=first;row<matches.size();++row) {
        const auto y=mRECT.T+static_cast<float>((row-drawOffset)*libraryRowHeight);
        if(y>=mRECT.B)break;
        const auto& item=catalog.patches()[matches[row]];
        const IRECT bounds(mRECT.L,y,mRECT.R-18,y+libraryRowHeight);
        const bool isSelected=item.id==selected;
        if(isSelected) {
            g.FillRect(appearance.selectedRow,bounds);
            g.FillRect(appearance.accent,IRECT(mRECT.L,y,mRECT.L+4,y+libraryRowHeight));
        }
        else if(row%2==1)g.FillRect(appearance.background,bounds);
        if(item.id==keyboardSelection && !isSelected)
            g.DrawRect(appearance.accent,IRECT(bounds.L+1,bounds.T+1,bounds.R-1,bounds.B-1),nullptr,1.f);
        const IText text(Typography::body,appearance.text,"Synth1XUI",EAlign::Near);
        g.DrawText(IText(16.f,item.favorite ? appearance.accent : appearance.muted,"Synth1XUI"),item.favorite ? "+" : "-",IRECT(mRECT.L,y,mRECT.L+32,y+libraryRowHeight));
        if(item.patch.color) {
            const auto rgb=*item.patch.color;
            g.FillRect(IColor(255,(rgb>>16)&255,(rgb>>8)&255,rgb&255),
                       IRECT(mRECT.L+34,y+libraryRowHeight/2-5,mRECT.L+42,y+libraryRowHeight/2+5));
        }
        const auto label=item.patch.name+(item.error.empty() ? "" : " [Cannot load]");
        const auto titleText=isSelected ? text.WithFont("Synth1XUIBold").WithFGColor(appearance.displayText) : text;
        const auto tags=rowTags(item);
        const auto hovered=hoverY>=y && hoverY<y+libraryRowHeight
            ? synth1x::editor::editorLibraryTarget(hoverX-mRECT.L,mRECT.W(),tags) : EditorLibraryTarget{};
        const auto drawFitted=[&](const IText& style,const std::string& value,const IRECT& cell,bool keepEnd=false,bool underline=false) {
            const auto measure=[&](std::string_view text) {
                IRECT measured;const std::string copy(text);g.MeasureText(style,copy.c_str(),measured);return measured.W();
            };
            const auto fitted=synth1x::editor::editorFitText(value,cell.W(),measure,keepEnd);
            g.DrawText(style,fitted.c_str(),cell);
            if(underline)g.DrawLine(appearance.accent,cell.L,cell.MH()+8,cell.L+measure(fitted),cell.MH()+8,nullptr,1.f);
        };
        drawFitted(titleText,label,IRECT(mRECT.L+columns.nameLeft,y,mRECT.L+columns.nameRight,y+libraryRowHeight));
        const bool bankHover=hovered.action==LibraryRowAction::bank && !item.bankId.empty();
        drawFitted(text.WithSize(Typography::label).WithFGColor(bankHover ? appearance.accent : appearance.muted),item.bankName,
                   IRECT(mRECT.L+columns.bankLeft,y,mRECT.L+columns.bankRight,y+libraryRowHeight),true,bankHover);
        for(const auto& tag:tags) {
            const bool tagHover=hovered.action==LibraryRowAction::tag && hovered.tag==tag.text;
            const auto style=text.WithSize(Typography::label).WithFGColor(tagHover ? appearance.accent : tag.automatic ? appearance.muted : appearance.text);
            const IRECT cell(mRECT.L+tag.left,y,mRECT.L+tag.left+tag.width,y+libraryRowHeight);
            drawFitted(style,tag.text,cell,false,tagHover);
        }
    }
    g.PathClipRegion(IRECT());
    g.FillRoundRect(appearance.background,scrollTrack(),4.f);
    if(matches.size()>visibleRows)g.FillRoundRect(draggingScroll ? appearance.accent : appearance.muted,scrollThumb(),4.f);
}

void CatalogListControl::OnMouseDown(float x,float y,const IMouseMod& modifiers) {
    resetScrollGesture();
    if(x>=mRECT.R-18) {
        if(modifiers.R || matches.size()<=visibleRows)return;
        OnEndAnimation();drawOffset=offset;
        const auto thumb=scrollThumb();
        draggingScroll=true;
        scrollGrab=thumb.Contains(x,y) ? y-thumb.T : thumb.H()/2;
        dragScroll(y);return;
    }
#ifdef OS_IOS
    if(modifiers.IsTouch() && !modifiers.R) {
        swipeTouch=modifiers.touchID;
        swipe.emplace(x,y);
        if(drawOffset!=offset)scrollTo(drawOffset);
        return;
    }
#endif
    activateRow(x,y,modifiers);
}

void CatalogListControl::activateRow(float x,float y,const IMouseMod& modifiers) {
    const auto row=rowAt(y);
    if(!row)return;
    const auto index=matches[*row];const auto& item=catalog.patches()[index];
    if(modifiers.R) {
        if(item.favorite && item.error.empty())
            assignProgram(this,item.id,x,y);
        return;
    }
    const auto target=targetAt(x,item);
    switch(target.action) {
        case LibraryRowAction::favorite: {
            const auto id=item.id;const bool value=!item.favorite;favorite(id,value);break;
        }
        case LibraryRowAction::bank: {const auto id=item.bankId;filterBank(id);break;}
        case LibraryRowAction::tag: filterTag(target.tag);break;
        case LibraryRowAction::load: load(index);break;
        case LibraryRowAction::none: break;
    }
}

void CatalogListControl::OnMouseDrag(float x,float y,float,float,const IMouseMod& modifiers) {
    if(draggingScroll)dragScroll(y);
    else if(swipe && swipeTouch==modifiers.touchID && mRECT.H()>0 && visibleRows>0)
        if(const auto next=swipe->move(x,y,offset,mRECT.H()/visibleRows))
            scrollTo(*next);
}

void CatalogListControl::OnMouseUp(float x,float y,const IMouseMod& modifiers) {
    if(swipe && swipeTouch==modifiers.touchID) {
        const bool tap=swipe->isTap(x,y) && mRECT.Contains(x,y) && x<mRECT.R-18;
        if(!tap)OnMouseDrag(x,y,0,0,modifiers);
        swipe.reset();
        if(tap)activateRow(x,y,modifiers);
    }
    draggingScroll=false;SetDirty(false);
}

void CatalogListControl::OnTouchCancelled(float,float,const IMouseMod&) {
    resetScrollGesture();SetDirty(false);
}

void CatalogListControl::OnResize() {
    resetScrollGesture();
}

void CatalogListControl::resetScrollGesture() {
    swipe.reset();
    draggingScroll=false;
}

void CatalogListControl::OnMouseOver(float x,float y,const IMouseMod& mod) {
    hoverX=x;hoverY=y;
    EditorLibraryTarget target;
    const auto row=rowAt(y);
    if(x>=mRECT.R-18)SetTooltip("Drag to scroll through matching sounds.");
    else if(row) {
        const auto& item=catalog.patches()[matches[*row]];
        target=targetAt(x,item);
        const auto action=target.action;
        auto tooltip=item.patch.name+"\n"+item.bankName+"\n"+host::PatchCatalog::tagText(item.allTags());
        if(action==LibraryRowAction::bank)tooltip+="\nClick to filter this bank.";
        if(action==LibraryRowAction::tag) {
            const auto explanation=item.automaticTagExplanation(target.tag);
            tooltip=explanation.empty() ? "Manual tag: "+target.tag+"." : explanation;
            tooltip+=" Click to toggle this tag filter.";
        }
        if(item.favorite && item.error.empty())tooltip+="\nRight-click to assign a Program Change number.";
        SetTooltip(tooltip.c_str());
    }
    else SetTooltip("Click a sound name to audition, a bank to filter, or a tag to toggle its filter.");
    GetUI()->SetMouseCursor(target.action==LibraryRowAction::none ? ECursor::ARROW : ECursor::HAND);
    IControl::OnMouseOver(x,y,mod);
    if(row!=hoveredRow || target.action!=hoveredTarget.action || target.tag!=hoveredTarget.tag) {
        hoveredRow=row;
        hoveredTarget=std::move(target);
        SetDirty(false);
    }
}
void CatalogListControl::OnMouseOut() {
    hoverX=hoverY=-1;hoveredRow.reset();hoveredTarget={};
    GetUI()->SetMouseCursor();IControl::OnMouseOut();SetDirty(false);
}

void CatalogListControl::OnMouseWheel(float,float,const IMouseMod&,float delta) {
    if(delta!=0)scrollTo(offset-delta*3.);
}

void CatalogListControl::OnDrop(const char* path) {import({path});}

void CatalogListControl::OnDropMultiple(const std::vector<const char*>& paths) {
    if(!paths.empty())import(std::vector<std::string>(paths.begin(),paths.end()));
}

LibraryFiltersControl::LibraryFiltersControl(const IRECT& bounds,
    std::function<void(const EditorLibraryFilter&)> remove,
    std::function<void(IControl*,const std::vector<EditorLibraryFilter>&,const IRECT&)> more)
    : IControl(bounds),remove(std::move(remove)),more(std::move(more)) {}

void LibraryFiltersControl::setFilters(std::vector<EditorLibraryFilter> value)
{
    if(filters==value)return;
    filters=std::move(value);hoverX=-1;SetTooltip("");SetDirty(false);
}

std::vector<EditorLibraryFilterChip> LibraryFiltersControl::chips() const
{
    const auto appearance=controlAppearance(*this);
    return editorLibraryFilterChips(filters,mRECT.W(),[&](const std::string& label) {
        IRECT bounds;GetUI()->MeasureText(IText(Typography::button,appearance.text,"Synth1XUI"),label.c_str(),bounds);
        return bounds.W();
    });
}

void LibraryFiltersControl::Draw(IGraphics& g)
{
    const auto appearance=controlAppearance(*this);
    if(filters.empty()) {
#ifndef OS_IOS
        g.DrawText(IText(Typography::auxiliary,appearance.muted,"Synth1XUI",EAlign::Far),
            "Ctrl/Cmd+F: Search   /   Up/Down: Browse   /   Enter: Load",mRECT);
#endif
        return;
    }
    const auto text=IText(Typography::button,appearance.text,"Synth1XUI",EAlign::Near);
    const auto measure=[&](std::string_view value) {
        IRECT bounds;const std::string copy(value);g.MeasureText(text,copy.c_str(),bounds);return bounds.W();
    };
    for(const auto& chip:chips()) {
        const auto bounds=IRECT(mRECT.L+chip.left,mRECT.T,mRECT.L+chip.left+chip.width,mRECT.B);
        const bool hover=hoverX>=chip.left && hoverX<chip.left+chip.width;
        g.FillRoundRect(hover ? appearance.selectedRow : appearance.panel,bounds,3.f);
        g.DrawRoundRect(hover ? appearance.accent : appearance.border,bounds,3.f,nullptr,.5f);
        const auto label=chip.remaining ? editorLibraryMoreFilters(chip.remaining) : filters[chip.index].label;
        const float labelWidth=bounds.W()-(chip.remaining ? 16.f : 30.f);
        const auto fitted=!chip.remaining && filters[chip.index].kind==LibraryFilterKind::bank
            ? "Bank: "+editorFitText(std::string_view(label).substr(6),labelWidth-measure("Bank: "),measure,true)
            : editorFitText(label,labelWidth,measure);
        g.DrawText(text.WithFGColor(hover ? appearance.accent : appearance.text),fitted.c_str(),
            IRECT(bounds.L+8,bounds.T,bounds.R-(chip.remaining ? 8.f : 22.f),bounds.B));
        if(!chip.remaining) {
            const float x=bounds.R-11,y=bounds.MH();
            g.DrawLine(hover ? appearance.accent : appearance.muted,x-3,y-3,x+3,y+3,nullptr,1.f);
            g.DrawLine(hover ? appearance.accent : appearance.muted,x-3,y+3,x+3,y-3,nullptr,1.f);
        }
    }
}

void LibraryFiltersControl::OnMouseDown(float x,float y,const IMouseMod& modifiers)
{
    if(!modifiers.L || y<mRECT.T || y>=mRECT.B)return;
    const auto layout=chips();const auto* chip=editorLibraryFilterChipAt(x-mRECT.L,layout);
    if(!chip)return;
    if(chip->remaining) {
        const std::vector<EditorLibraryFilter> hidden(filters.begin()+chip->index,filters.end());
        const IRECT anchor(mRECT.L+chip->left,mRECT.T,mRECT.L+chip->left+chip->width,mRECT.B);
        more(this,hidden,anchor);
    } else {
        // The callback refreshes this control, so do not borrow its filter value.
        const auto filter=filters[chip->index];remove(filter);
    }
}

void LibraryFiltersControl::OnMouseOver(float x,float y,const IMouseMod& modifiers)
{
    IControl::OnMouseOver(x,y,modifiers);hoverX=x-mRECT.L;
    const auto layout=chips();const auto* chip=editorLibraryFilterChipAt(hoverX,layout);
    GetUI()->SetMouseCursor(chip ? ECursor::HAND : ECursor::ARROW);
    const auto tooltip=chip ? chip->remaining ? "Remove a hidden filter" : "Remove "+filters[chip->index].label
        : std::string("Ctrl/Cmd+F: Search. Up/Down: Browse. Enter: Load. Tags match all selected conditions.");
    SetTooltip(tooltip.c_str());SetDirty(false);
}

void LibraryFiltersControl::OnMouseOut()
{
    IControl::OnMouseOut();hoverX=-1;GetUI()->SetMouseCursor(ECursor::ARROW);SetDirty(false);
}

SearchControl::SearchControl(const IRECT& bounds, const char* text, const IText& style,
              std::function<void(const char*)> change,const char* placeholder)
    : IEditableTextControl(bounds,text,style,COLOR_TRANSPARENT), onChange(std::move(change)),placeholder(placeholder)
{
    // Native iOS text fields default to the SDK's seven-character dial limit.
    SetTextEntryLength(8192);
}

void SearchControl::Draw(IGraphics& g) {
    const auto appearance=controlAppearance(*this);
    mBGColor=appearance.panel;
    mText=mText.WithFGColor(appearance.text);
    IEditableTextControl::Draw(g);
    if(!*GetStr() && !placeholder.empty())
        g.DrawText(GetText().WithFGColor(appearance.muted),placeholder.c_str(),mRECT.GetPadded(-10.f));
}

void SearchControl::OnTextEntryCompletion(const char* text, int value) {
    IEditableTextControl::OnTextEntryCompletion(text,value);
    onChange(text);
}

namespace {
void drawChoiceField(IGraphics& g,const IRECT& bounds,const char* title,float labelWidth,const char* value,
                     const NativeAppearance& appearance,const IColor& labelColor)
{
    const IText label{Typography::auxiliary,labelColor,"Synth1XUI"};
    if(labelWidth>0) g.DrawText(label,title,IRECT(bounds.L,bounds.T,bounds.L+labelWidth-2,bounds.B));
    const auto box=IRECT(bounds.L+labelWidth,bounds.T,bounds.R,bounds.B);
    g.FillRoundRect(appearance.panel,box,3.f);
    g.DrawRoundRect(appearance.controlEdge,box,3.f,nullptr,.5f);
    g.DrawText(label.WithFGColor(appearance.text),value,IRECT(box.L,box.T,box.R-22,box.B));
    const float x=bounds.R-11,y=bounds.MH();
    g.FillTriangle(appearance.muted,x-4,y-2,x+4,y-2,x,y+3);
}
}

ChoiceFieldControl::ChoiceFieldControl(const IRECT& bounds,const char* title,float width,
                                       const char* value,IActionFunction callback)
    : IControl(bounds),label(title),text(value),labelWidth(width),action(std::move(callback)) {}

void ChoiceFieldControl::Draw(IGraphics& g) {
    const auto appearance=controlAppearance(*this);
    drawChoiceField(g,mRECT,label.c_str(),labelWidth,text.c_str(),appearance,appearance.muted);
}

void ChoiceFieldControl::OnMouseDown(float,float,const IMouseMod&) {
    if(action)action(this);
}

void ChoiceFieldControl::setText(const char* value) {
    if(text==value)return;
    text=value;SetDirty(false);
}

DisplayScaleControl::DisplayScaleControl(const IRECT& bounds,std::function<void(float)> change,std::function<void(float)> saveDefault)
    : IControl(bounds),onChange(std::move(change)),onSaveDefault(std::move(saveDefault))
{
    SetTooltip("Type a display percentage (50–400%), or click the arrow to choose. Shows the actual UI scale, excluding OS DPI scaling.");
}

IRECT DisplayScaleControl::valueBounds() const {
    return IRECT(mRECT.L+42,mRECT.T,mRECT.R-22,mRECT.B);
}

void DisplayScaleControl::setScale(float next) {
    if(next==scale)return;
    scale=next;
    auto label=synth1x::editor::editorScaleText(next);
    if(label==text)return;
    text=std::move(label);SetDirty(false);
}

void DisplayScaleControl::Draw(IGraphics& g) {
    const auto appearance=controlAppearance(*this);
    drawChoiceField(g,mRECT,"Scale",42,text.c_str(),appearance,appearance.text);
}

void DisplayScaleControl::OnMouseDown(float x,float,const IMouseMod&) {
    const auto appearance=controlAppearance(*this);
    if(x>=valueBounds().L && x<valueBounds().R)
        GetUI()->CreateTextEntry(*this,IText(Typography::auxiliary,appearance.text,"Synth1XUI"),valueBounds(),text.c_str());
    else {
        menu.Clear();
        for(const int percent:synth1x::editor::editorScaleChoices)
            menu.AddItem((std::to_string(percent)+"%").c_str())->SetChecked(std::abs(scale*100.f-percent)<.05f);
        menu.AddSeparator();
        menu.AddItem("Set Current Zoom Level as Default");
        GetUI()->CreatePopupMenu(*this,menu,mRECT);
    }
}

void DisplayScaleControl::OnMouseDblClick(float x,float y,const IMouseMod& mod) {
    OnMouseDown(x,y,mod);
}

void DisplayScaleControl::OnTextEntryCompletion(const char* value,int) {
    if(const auto requested=synth1x::editor::editorScaleFromText(value ? value : ""))onChange(*requested);
    SetDirty(false);
}

void DisplayScaleControl::OnPopupMenuSelection(IPopupMenu* selection,int) {
    if(!selection)return;
    const int index=selection->GetChosenItemIdx();
    if(index>=0 && index<static_cast<int>(synth1x::editor::editorScaleChoices.size()))
        onChange(synth1x::editor::editorScaleChoices[index]/100.f);
    else if(index==static_cast<int>(synth1x::editor::editorScaleChoices.size())+1)
        onSaveDefault(scale);
}
}
