#include <gtest/gtest.h>
#include "host/ProcessorBridge.h"
#include "patch/PatchFormat.h"
#include "patch/Synth1EnvelopeTime.h"
#include "../tools/host_scenarios.h"
#include "support/StateDocument.h"
#include <array>
#include <bit>
#include <cmath>
#include <initializer_list>
#include <limits>
#include <locale>
#include <utility>

namespace
{
struct CommaDecimal : std::numpunct<char>
{
    char do_decimal_point() const override {return ',';}
};
struct ScopedCommaLocale
{
    std::locale previous=std::locale();
    ScopedCommaLocale(){std::locale::global(std::locale(previous,new CommaDecimal));}
    ~ScopedCommaLocale(){std::locale::global(previous);}
};
using synth1x::host::ProcessorBridge;
using Stereo=std::array<std::array<float,64>,2>;
Stereo render(ProcessorBridge& p,int block)
{
    if(block==1)EXPECT_TRUE(p.enqueueMidi(13,0x90,60,100));
    if(block==400)EXPECT_TRUE(p.enqueueMidi(29,0x80,60,0));
    Stereo out{};EXPECT_TRUE(p.process(out[0].data(),out[1].data(),64,120));return out;
}
}

TEST(PatchFormat, Version200PreservesEveryFloatAndEscapedNameExactly)
{
    ProcessorBridge processor;auto patch=synth1x::parseContinuousPatch(processor.savePatch());
    patch.name=R"(Owned #1; "quoted" \ patch, 日本語)";
    for(int i=0;i<129;++i)if(i!=126)
    {
        const auto& info=processor.parameter(i);
        patch.values[i]=static_cast<float>(info.minimum+(info.maximum-info.minimum)*0.371234567);
    }
    const auto text=synth1x::formatContinuousPatch(patch);
    EXPECT_TRUE(text.starts_with("ver=200\n"));
    const auto decoded=synth1x::parseContinuousPatch(text);
    EXPECT_EQ(decoded.name,patch.name);
    for(int i=0;i<129;++i)if(i!=126)
        EXPECT_EQ(std::bit_cast<uint32_t>(decoded.values[i]),std::bit_cast<uint32_t>(patch.values[i]))<<i;
    std::string error;ASSERT_TRUE(processor.loadPatch(text,error))<<error;
    EXPECT_EQ(processor.savePatch(),text);
    EXPECT_EQ(processor.currentPatchName(),patch.name);
    processor.prepare(44100,64);render(processor,0);
    EXPECT_EQ(processor.mappedVersion(),200);
    std::array<int,99> controls;EXPECT_FALSE(processor.readNativeControls(controls));
}

TEST(PatchFormat, LegacyDiodeAliasKeepsItsSourceValueAndRendersAsDiode)
{
    const auto patch=[](int filter)
    {
        return "Diode alias test\nver=106\n0,1\n5,0\n14," + std::to_string(filter)
            + "\n19,60\n20,60\n25,0\n27,127\n29,100\n";
    };
    ProcessorBridge diode,alias,exported,restored;
    std::string error;
    ASSERT_TRUE(diode.loadPatch(patch(4),error))<<error;
    ASSERT_TRUE(alias.loadPatch(patch(5),error))<<error;
    const auto exportedText=alias.savePatch();
    EXPECT_EQ(synth1x::parseContinuousPatch(exportedText).values[14],5.0f);
    ASSERT_TRUE(exported.loadPatch(exportedText,error))<<error;
    const auto state=alias.saveState();
    restored.restoreState(state.data(),static_cast<int>(state.size()));
    for(auto* processor:{&diode,&alias,&exported,&restored})processor->prepare(44100,64);
    bool audible=false;
    for(int block=0;block<40;++block)
    {
        const auto expected=render(diode,block);
        EXPECT_EQ(render(alias,block),expected)<<block;
        EXPECT_EQ(render(exported,block),expected)<<block;
        EXPECT_EQ(render(restored,block),expected)<<block;
        for(float sample:expected[0])audible=audible || std::abs(sample)>1e-5f;
    }
    EXPECT_TRUE(audible);
    std::array<int,99> controls{};
    ASSERT_TRUE(alias.readNativeControls(controls));
    EXPECT_EQ(controls[14],5);
}

TEST(PatchFormat, DecimalParsingIsLocaleIndependentAndRejectsInvalidRanges)
{
    const ScopedCommaLocale locale;
    ProcessorBridge processor;
    const auto original=processor.savePatch();
    const auto entry=original.find("\n19,")+1;
    ASSERT_NE(entry,0u);
    const auto end=original.find('\n',entry);
    const auto withValue=[&](const std::string& token)
    {
        auto text=original;text.replace(entry,end-entry,"19,"+token);return text;
    };
    for(const auto& [token,expected]:std::array<std::pair<const char*,float>,6>{{
        {".5",.5f},{"5.",5.f},{"1.25e+1",12.5f},{"1.25E-1",.125f},
        {"1.40129846e-45",std::numeric_limits<float>::denorm_min()},{"-0",-0.f}}})
    {
        const auto patch=synth1x::parseContinuousPatch(withValue(token));
        EXPECT_EQ(std::bit_cast<uint32_t>(patch.values[19]),std::bit_cast<uint32_t>(expected))<<token;
    }
    const auto before=processor.saveState();
    for(const auto* token:{"+1","1e","1e+","1.2.3","0x1p0","1 2","nan","inf","1e1000","1e-1000"})
    {
        std::string error;
        EXPECT_FALSE(processor.loadPatch(withValue(token),error))<<token;
        EXPECT_EQ(processor.saveState(),before)<<token;
    }
}

TEST(PatchFormat, FractionalDialsBypassLegacyConversionAndSurviveStateRecall)
{
    ProcessorBridge source;auto patch=synth1x::parseContinuousPatch(source.savePatch());
    patch.values[16]=64.25f;patch.values[19]=37.25f;patch.values[52]=0.125f;
    std::string error;ASSERT_TRUE(source.loadPatch(synth1x::formatContinuousPatch(patch),error))<<error;
    const auto state=source.saveState();
    EXPECT_EQ(stateinspection::attribute(*stateinspection::document(state),"stateVersion"),"3");
    EXPECT_EQ(stateinspection::attribute(*stateinspection::document(state),"patchFormat"),"200");
    ProcessorBridge restored;restored.restoreState(state.data(),static_cast<int>(state.size()));
    EXPECT_EQ(restored.saveState(),state);EXPECT_EQ(restored.savePatch(),source.savePatch());
    source.prepare(44100,64);restored.prepare(44100,64);
    for(int i=0;i<700;++i)EXPECT_EQ(render(source,i),render(restored,i))<<i;
    synth1x::RenderControls mapped;ASSERT_TRUE(synth1x::readMappedSynthParams(source,mapped));
    EXPECT_FLOAT_EQ(mapped.cutoffIndex,(37.25f/127.0f)*1023.0f);
    EXPECT_FLOAT_EQ(mapped.chorus.time,0.125f/127.0f);
    EXPECT_FLOAT_EQ(mapped.filterEnv.decaySec,0.01f*std::pow(6000.f,64.25f/127.f));
}

TEST(PatchFormat, ImportedNativeFilesExportResolvedDialsWithoutDoubleConversion)
{
    for(int version:{100,104,105,106,107,108,109,110,111,112,113})
    {
        SCOPED_TRACE(version);ProcessorBridge source,restored;std::string error;
        ASSERT_TRUE(source.loadPatch("Owned converted patch\nver="+std::to_string(version)+
            "\n19,91\n29,73\n16,64\n52,0\n75,52\n84,31\n",error))<<error;
        source.setNormalizedValue(19,37.25/127.0);
        const auto text=source.savePatch();
        ASSERT_TRUE(restored.loadPatch(text,error))<<error;
        EXPECT_EQ(restored.savePatch(),text);
        source.prepare(44100,64);restored.prepare(44100,64);
        for(int i=0;i<700;++i)EXPECT_EQ(render(source,i),render(restored,i))<<i;
    }
}

TEST(PatchFormat, LegacySnapshotsPreserveMappedControlsAndAudioBeforeFirstRender)
{
    const auto check=[](const char* input, std::initializer_list<std::pair<int,float>> expectedDials)
    {
        SCOPED_TRACE(input);
        ProcessorBridge source,restored;
        std::string error;
        ASSERT_TRUE(source.loadPatch(input,error))<<error;
        const auto before=source.saveState();
        const auto saved=synth1x::parseContinuousPatch(source.savePatch());
        EXPECT_EQ(source.saveState(),before);
        for(const auto& [index,value]:expectedDials)EXPECT_EQ(saved.values[index],value)<<index;
        ASSERT_TRUE(restored.loadPatch(synth1x::formatXmlPatch(saved),error))<<error;
        source.prepare(44100,64);restored.prepare(44100,64);
        bool audible=false;
        for(int block=0;block<128;++block)
        {
            const auto expected=render(source,block);
            ASSERT_EQ(render(restored,block),expected)<<block;
            for(float sample:expected[0])audible=audible || std::abs(sample)>1e-5f;
        }
        EXPECT_TRUE(audible);
    };
    check("Pad\nver=101\n5,127\n7,64\n",{{7,0}});
    check("5,127\n7,64\n",{{7,0}});
    check("Lead\nver=99\n5,127\n7,1\n10,1\n11,115\n12,7\n13,31\n14,5\n38,1\n73,1\n93,3\n",
          {{7,1},{12,17},{13,28},{14,5},{93,5}});
    check("5,127\n7,64\n13,31\n38,1\n73,2\n74,3\n91,17\n92,43\n93,6\n94,8\n",
          {{7,0},{13,28},{73,1},{74,1},{91,0},{92,0},{93,4},{94,16}});
    check("Native\nver=113\n5,127\n7,64\n",{{7,64}});
}

TEST(PatchFormat, LegacyExportRetainsLiveFractionalControlsAndMapsOldIntegerStates)
{
    ProcessorBridge source,restored;
    std::string error;
    ASSERT_TRUE(source.loadPatch("Pad\nver=101\n5,127\n7,64\n25,10\n27,64\n",error))<<error;
    source.setNormalizedValue(25,10.25/127.0);
    ASSERT_TRUE(source.setMidiDestination(0,-1));
    const auto live=synth1x::parseContinuousPatch(source.savePatch());
    EXPECT_EQ(live.values[25],10.25f);
    EXPECT_EQ(live.values[27],64.f);
    EXPECT_EQ(live.values[87],-1.f);

    auto legacy=stateinspection::document(source);
    legacy->RootElement()->SetAttribute("stateVersion",1);
    legacy->RootElement()->DeleteAttribute("nativeSource");
    const auto bytes=stateinspection::bytes(*legacy);
    source.restoreState(bytes.data(),static_cast<int>(bytes.size()));
    ASSERT_EQ(stateinspection::attribute(*stateinspection::document(source),"stateVersion"),"1");
    const auto saved=synth1x::parseContinuousPatch(source.savePatch());
    EXPECT_EQ(saved.values[25],24.f);
    EXPECT_EQ(saved.values[27],93.f);
    EXPECT_EQ(saved.values[87],-1.f);
    ASSERT_TRUE(restored.loadPatch(synth1x::formatXmlPatch(saved),error))<<error;
    source.prepare(44100,64);restored.prepare(44100,64);
    for(int block=0;block<128;++block)ASSERT_EQ(render(restored,block),render(source,block))<<block;
}

TEST(PatchFormat, InvalidContinuousFilesPreserveProgramAndState)
{
    ProcessorBridge p;std::string error;ASSERT_TRUE(p.loadProgram(p.savePatch(),7,error));
    const auto text=p.savePatch();const auto before=p.saveState();
    for(const auto& suffix:{"19,nan\n","19,inf\n","19,1e1000\n","19,1junk\n","19,128\n",
                           "-1,0\n","129,0\n","126,113\n","19,1\n","ver=200\n"})
    {
        EXPECT_FALSE(p.loadProgram(text+suffix,3,error))<<suffix;
        EXPECT_EQ(p.saveState(),before);EXPECT_EQ(p.currentProgram(),7);
    }
    for(const auto& bad:{"ver=200\n19,37.25\n","ver=199\n19,37\n","ver=201\n19,37\n","ver=113\n19,37.25\n"})
    {EXPECT_FALSE(p.loadPatch(bad,error))<<bad;EXPECT_EQ(p.saveState(),before);}
    auto bad=stateinspection::document(before);bad->RootElement()->SetAttribute("patchFormat","201");
    const auto bytes=stateinspection::bytes(*bad);p.restoreState(bytes.data(),static_cast<int>(bytes.size()));
    EXPECT_EQ(p.saveState(),before);
}

TEST(PatchFormat, ContinuousFileEnablesFractionalModeAfterLegacyStateRestore)
{
    ProcessorBridge p;auto legacy=stateinspection::document(p);legacy->RootElement()->SetAttribute("stateVersion","2");
    legacy->RootElement()->DeleteAttribute("nativeSource");
    const auto bytes=stateinspection::bytes(*legacy);p.restoreState(bytes.data(),static_cast<int>(bytes.size()));
    ASSERT_EQ(stateinspection::attribute(*stateinspection::document(p),"stateVersion"),"2");
    auto patch=synth1x::parseContinuousPatch(p.savePatch());patch.values[19]=37.25f;
    std::string error;ASSERT_TRUE(p.loadPatch(synth1x::formatContinuousPatch(patch),error))<<error;
    EXPECT_EQ(stateinspection::attribute(*stateinspection::document(p),"stateVersion"),"3");
    p.prepare(44100,64);render(p,0);synth1x::RenderControls mapped;
    ASSERT_TRUE(synth1x::readMappedSynthParams(p,mapped));
    EXPECT_FLOAT_EQ(mapped.cutoffIndex,(37.25f/127.f)*1023.f);
}

TEST(PatchFormat, DialCommentsWithEqualsDoNotBecomeDuplicateParameters)
{
    ProcessorBridge processor;
    std::string error;
    const std::string source="Pad\nver=113\ninfo=pad # bank=A\n19,64 # cutoff=64\n20,12 ; resonance=12\n";
    ASSERT_TRUE(processor.loadPatch(source,error))<<error;
    const auto saved=synth1x::parseContinuousPatch(processor.savePatch());
    EXPECT_EQ(saved.metadata,std::vector<std::string>{"info=pad # bank=A"});
}

TEST(PatchFormat, MetadataSurvivesEditsExportAndProjectRecall)
{
    ProcessorBridge source;std::string error;
    const std::string legacy="Owned metadata patch\nver=113\ncolor=cyan\nfuture=opaque # literal; value\nfuture=second\n19,64\n";
    ASSERT_TRUE(source.loadPatch(legacy,error))<<error;
    const auto expected=synth1x::readPatchMetadata(legacy);
    source.setNormalizedValue(19,37.25/127.0);
    auto exported=synth1x::parseContinuousPatch(source.savePatch());
    EXPECT_EQ(exported.metadata,expected);
    EXPECT_EQ(synth1x::patchColor(exported.metadata),0x00ffffu);
    ProcessorBridge restored;
    const auto state=source.saveState();
    restored.restoreState(state.data(),static_cast<int>(state.size()));
    EXPECT_EQ(restored.savePatch(),source.savePatch());
    exported.name="Renamed # patch";
    ASSERT_TRUE(restored.loadPatch(synth1x::formatContinuousPatch(exported),error))<<error;
    EXPECT_EQ(synth1x::parseContinuousPatch(restored.savePatch()).metadata,expected);
    EXPECT_EQ(synth1x::parseContinuousPatch(restored.savePatch()).name,exported.name);
    ProcessorBridge plain;
    ASSERT_TRUE(restored.loadPatch(plain.savePatch(),error))<<error;
    EXPECT_TRUE(synth1x::parseContinuousPatch(restored.savePatch()).metadata.empty());
}

TEST(PatchFormat, NamedColorsAndOpaqueUnknownValues)
{
    const std::vector<std::string> names{"red","green","blue","yellow","magenta","cyan"};
    const unsigned expected[]{0xff0000,0x00ff00,0x0000ff,0xffff00,0xff00ff,0x00ffff};
    for(std::size_t i=0;i<names.size();++i)
        EXPECT_EQ(synth1x::patchColor({"color="+names[i]}),expected[i]);
    for(const auto* value:{"default","unknown","16711680",""})
        EXPECT_FALSE(synth1x::patchColor({std::string("color=")+value}));
    ProcessorBridge processor;
    auto patch=synth1x::parseContinuousPatch(processor.savePatch());
    patch.metadata={"color=unknown","custom=value","custom=another"};
    EXPECT_EQ(synth1x::parseContinuousPatch(synth1x::formatContinuousPatch(patch)).metadata,patch.metadata);
    for(const auto* line:{"ver=113","name=duplicate","color=red\n19,1"})
    {
        patch.metadata={line};
        EXPECT_THROW(synth1x::formatContinuousPatch(patch),std::runtime_error);
    }
}

TEST(PatchFormat, HeadersDoNotChangeLoadedControlsOrAudio)
{
    ProcessorBridge plain,colored;std::string error;
    const std::string body="ver=113\n19,64\n29,80\n";
    ASSERT_TRUE(plain.loadPatch("Owned\n"+body,error))<<error;
    ASSERT_TRUE(colored.loadPatch("Owned\n"+body+"color=green\nfuture=opaque\n",error))<<error;
    EXPECT_EQ(synth1x::parseContinuousPatch(plain.savePatch()).values,
              synth1x::parseContinuousPatch(colored.savePatch()).values);
    plain.prepare(44100,64);colored.prepare(44100,64);
    for(int block=0;block<450;++block)EXPECT_EQ(render(plain,block),render(colored,block));
}

TEST(PatchFormat, XmlDetectionKeepsLegacyTitlesAndRejectsUnknownMarkup)
{
    ProcessorBridge processor;
    std::string error;
    for(const auto* name:{"<!Lead!>", "<?Pad?>"})
    {
        const auto text=std::string(name)+"\nver=113\n19,50\n";
        ASSERT_TRUE(processor.loadPatch(text,error))<<error;
        EXPECT_EQ(processor.currentPatchName(),name);
        EXPECT_EQ(synth1x::parseContinuousPatch(processor.savePatch()).values[19],50.f);
    }
    for(const auto* text:{"<Lead>\nver=113\n", " <Lead>\n# title\ncolor=red\n19,64\n",
                          "<Pad>\nver=200\n", "ver=200\nname=\"<Lead>\"\n", "Warm <Pad>\n", ""})
        EXPECT_FALSE(synth1x::isXmlPatch(text))<<text;
    for(const auto* text:{" \t\r\n<Unknown/>", "\xef\xbb\xbf <Synth1XPatch/>",
                          "<!DOCTYPE Synth1XPatch>\nver=113", "<!-- XML -->\n19,50",
                          "<?xml version=\"1.0\"?>\nver=113", "<Synth1XPatch\nver=113", "<html>Login</html>"})
    {
        EXPECT_TRUE(synth1x::isXmlPatch(text))<<text;
        EXPECT_THROW(synth1x::parseXmlPatch(text),std::runtime_error)<<text;
    }
}

TEST(PatchFormat, XmlRoundTripsEveryFloatAndOrderedMetadata)
{
    const ScopedCommaLocale locale;
    ProcessorBridge processor;
    auto patch=synth1x::parseContinuousPatch(processor.savePatch());
    patch.name=R"(日本語 "Sound" <Lead> & #1; \)";
    patch.metadata={"author=山田 & Jo","color=blue","future=<x> #opaque; =data",
                    "color=green","future=second","author=Another","opaque="};
    for(int i=0;i<129;++i)if(i!=126)
    {
        const auto& info=processor.parameter(i);
        patch.values[i]=static_cast<float>(info.minimum+(info.maximum-info.minimum)*0.10837296);
    }
    patch.values[0]=-0.f;
    patch.values[1]=std::numeric_limits<float>::denorm_min();
    patch.values[19]=37.25f;
    patch.values[86]=65535.f;
    patch.values[87]=-1.f;
    const auto xml=synth1x::formatXmlPatch(patch);
    EXPECT_TRUE(synth1x::isXmlPatch(xml));
    EXPECT_NE(xml.find(R"(<Synth1XPatch schemaVersion="1" patchFormat="200">)"),xml.npos);
    EXPECT_NE(xml.find("<Author>山田 &amp; Jo</Author>"),xml.npos);
    EXPECT_NE(xml.find("<Color>blue</Color>"),xml.npos);
    EXPECT_NE(xml.find("<Header>future=second</Header>"),xml.npos);
    EXPECT_NE(xml.find(R"(<Param id="19" value="37.25"/>)"),xml.npos);
    EXPECT_EQ(xml.find(R"(id="126")"),xml.npos);
    const auto decoded=synth1x::parseXmlPatch("\xef\xbb\xbf"+xml);
    EXPECT_EQ(decoded.name,patch.name);
    EXPECT_EQ(decoded.metadata,patch.metadata);
    EXPECT_EQ(synth1x::patchColor(decoded.metadata),0x00ff00u);
    EXPECT_EQ(decoded.values[126],113.f);
    for(int i=0;i<129;++i)if(i!=126)
        EXPECT_EQ(std::bit_cast<uint32_t>(decoded.values[i]),std::bit_cast<uint32_t>(patch.values[i]))<<i;
    EXPECT_EQ(synth1x::formatContinuousPatch(decoded),synth1x::formatContinuousPatch(patch));
    EXPECT_EQ(synth1x::formatXmlPatch(decoded),xml);
}

namespace
{
// An independent, compact fixture in reverse dial order.
std::string xmlFixture(const std::string& fields,const std::string& firstDial)
{
    std::string xml=R"(<Synth1XPatch patchFormat='200' schemaVersion='1'><Metadata>)"+fields+"</Metadata><Dials>";
    for(int i=128;i>0;--i)if(i!=126)
        xml+="<Param value='0' id='"+std::to_string(i)+"'/>";
    return xml+firstDial+"</Dials></Synth1XPatch>";
}
constexpr auto dialZero="<Param id='0' value='1.25e+1'/>";
}

TEST(PatchFormat, XmlReadsCompactFilesAndEntitiesWithNoDeclaration)
{
    auto patch=synth1x::parseXmlPatch(xmlFixture("<Name>A &lt;&#x65e5;&#26412;&gt;</Name><!-- comment -->"
        "<Author/><Header>key=&quot;text&quot;</Header>",dialZero));
    EXPECT_EQ(patch.values[0],12.5f);
    EXPECT_EQ(patch.name,"A <日本>");
    EXPECT_EQ(patch.metadata,(std::vector<std::string>{"author=","key=\"text\""}));
    EXPECT_EQ(synth1x::parseXmlPatch(xmlFixture("",dialZero)).name,"Untitled");
}

TEST(PatchFormat, RenameXmlChangesOnlyTheNameAndKeepsTheDialsAndHeaders)
{
    for(const auto* name:{"","<Name/>","<Name><![CDATA[Old & plain]]></Name>"})
    {
        const auto source=xmlFixture(std::string(name)+"<!-- keep --><Author>Jo</Author>"
            "<Header>type=one</Header><Header>type=two</Header><Color>blue</Color>",dialZero);
        const auto result=synth1x::renamePatchTitle(source,"日本語 & Pad #2");
        const auto before=synth1x::parseXmlPatch(source), after=synth1x::parseXmlPatch(result);
        EXPECT_EQ(after.name,"日本語 & Pad #2");
        EXPECT_EQ(after.metadata,before.metadata);
        EXPECT_EQ(after.values,before.values);
        EXPECT_NE(result.find("<!-- keep -->"),result.npos);
        EXPECT_NE(result.find("1.25e+1"),result.npos);
    }
}

TEST(PatchFormat, RenameText200KeepsExactDialsAndComments)
{
    const auto text=ProcessorBridge{}.savePatch();
    const auto tail=text.substr(text.find("\n0,"));
    const std::string header="# Header\r\nver=200\r\n";
    const std::string body="author=Jo\r\n; comment\r\ncolor=blue"+tail;
    const auto source=header+"  name=\"Old #1; Pad\" \r\n"+body;
    const auto result=synth1x::renamePatchTitle(source,"Pad #2; \"Warm\"");
    EXPECT_EQ(result,header+"  name=\"Pad #2; \\\"Warm\\\"\" \r\n"+body);
    for(const auto& input:{header+body, "Old\r\n"+header+body, source})
    {
        const auto updated=synth1x::renamePatchTitle(input,"Pad #2; \"Warm\"");
        const auto after=synth1x::parseContinuousPatch(updated);
        EXPECT_EQ(after.name,"Pad #2; \"Warm\"");
        EXPECT_EQ(after.values,synth1x::parseContinuousPatch(input).values);
        EXPECT_EQ(after.metadata,synth1x::readPatchMetadata(input));
        EXPECT_TRUE(updated.ends_with(body));
    }
}

TEST(PatchFormat, RenameLegacyKeepsTheSourceVersionAndSparseValues)
{
    const std::string body="ver=113\r\ncolor=cyan\r\n2,255\r\n21,128 ; original";
    const std::string source="# comment\r\n  Old  ; keep\r\n"+body;
    EXPECT_EQ(synth1x::renamePatchTitle(source,"Warm, bright"),"# comment\r\n  Warm, bright  ; keep\r\n"+body);
    EXPECT_EQ(synth1x::renamePatchTitle(body,"Bass"),"Bass\r\n"+body);
    EXPECT_EQ(synth1x::renamePatchTitle("Old\n2,1\n","New"),"New\n2,1\n");
    EXPECT_EQ(synth1x::renamePatchTitle("Old","New"),"New");
    EXPECT_THROW(synth1x::renamePatchTitle("2,1\n","New"),std::runtime_error);
    for(const auto* name:{"", "  ", "A\nB", "A\rB", "\xff", "1,2", "ver=200", "Pad #2", "Pad;echo"})
        EXPECT_THROW(synth1x::renamePatchTitle(source,name),std::runtime_error)<<name;
}

TEST(PatchFormat, XmlRequiresASingleSupportedCompleteSnapshot)
{
    const auto valid=xmlFixture("<Name>Test</Name>",dialZero);
    for(const auto& [original,replacement]:std::array<std::pair<const char*,const char*>,10>{{
        {"schemaVersion='1'","schemaVersion='2'"},{"patchFormat='200'","patchFormat='113'"},
        {"patchFormat='200'","patchFormat='200x'"},{"patchFormat='200'","extra='200'"},
        {"<Metadata>","<Metadata/><Metadata>"},{"<Dials>","<Extra/><Dials>"},
        {"<Dials>","text<Dials>"},{"<Dials>","<Dials extra='1'>"},
        {"</Dials>","</Dials><Dials/>"},{"</Synth1XPatch>","</Synth1XPatch><Other/>"}}})
    {
        auto text=valid;
        text.replace(text.find(original),std::string_view(original).size(),replacement);
        EXPECT_THROW(synth1x::parseXmlPatch(text),std::runtime_error)<<replacement;
    }
    for(const auto* dial:{"","<Param id='0' value='0'/><Param id='0' value='1'/>",
         "<Param id='-1' value='0'/>","<Param id='126' value='113'/>","<Param id='129' value='1'/>",
         "<Param id='0' value='128'/>","<Param id='0' value='-1'/>","<Param id='0'/>",
         "<Param id='0' value='1' bogus=''/>","<Param id='0' value='0'>a</Param>",
         "<Param id='0' value='1,5'/>","<Param id='0' value='nan'/>","<Param id='0' value='1e-1000'/>"})
        EXPECT_THROW(synth1x::parseXmlPatch(xmlFixture("",dial)),std::runtime_error)<<dial;
    auto patch=synth1x::parseXmlPatch(valid);
    patch.values[128]=1.25f;
    EXPECT_THROW(synth1x::formatXmlPatch(patch),std::runtime_error);
}

TEST(PatchFormat, XmlRejectsInvalidEncodingAndMetadataThatWouldAlterState)
{
    for(const auto* fields:{"<Name>A</Name><Name>B</Name>","<Name><Child/></Name>","<Unknown/>",
        "<Name>Bad\xc0\xaf</Name>","<Name>&#0;</Name>","<Name>&#xD800;</Name>",
        "<Name>&broken;</Name>","<Author>Bad&#10;ver=113</Author>","<Color>blue&#13;1,2</Color>",
        "<Header>ver=113</Header>","<Header> name=duplicate</Header>","<Header>1,2#=value</Header>",
        "<Header>missing delimiter</Header>","<Header>Foo=1\n2,3</Header>"})
        EXPECT_THROW(synth1x::parseXmlPatch(xmlFixture(fields,dialZero)),std::runtime_error)<<fields;
    const auto valid=xmlFixture("",dialZero);
    EXPECT_THROW(synth1x::parseXmlPatch("<?xml version='1.0' encoding='ISO-8859-1'?>"+valid),std::runtime_error);
    EXPECT_THROW(synth1x::parseXmlPatch("<!DOCTYPE Synth1XPatch>"+valid),std::runtime_error);
    EXPECT_THROW(synth1x::parseXmlPatch(valid+'\0'),std::runtime_error);
    auto patch=synth1x::parseXmlPatch(valid);
    for(const auto* line:{"name=bad","ver=200","\tver=113","author=a\n0,0","color=\xff"})
    {
        patch.metadata={line};
        EXPECT_THROW(synth1x::formatXmlPatch(patch),std::runtime_error)<<line;
    }
}
