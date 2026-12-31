#include "PatchFormat.h"
#include "PatchLoader.h"
#include "Synth1SourceRange.h"
#include "serialization/FiniteNumber.h"
#include <tinyxml2.h>
#include <charconv>
#include <cmath>
#include <iomanip>
#include <limits>
#include <locale>
#include <sstream>
#include <stdexcept>

namespace synth1x
{
namespace
{
template<class Value> Value number(std::string_view text)
{
    Value value{};
    const auto result=std::from_chars(text.data(),text.data()+text.size(),value);
    if(result.ec!=std::errc{} || result.ptr!=text.data()+text.size())
        throw std::runtime_error("Invalid patch number");
    return value;
}
template<> float number<float>(std::string_view text)
{
    // Patch tokens use decimal syntax; the state codec retains legacy strtod
    // spellings through the same locale-independent conversion primitive.
    if(text.empty() || text.front()=='+' || text.find_first_not_of("0123456789.eE+-")!=std::string_view::npos)
        throw std::runtime_error("Invalid patch number");
    const auto parsed=serialization::parseFiniteNumber(text);
    if(!parsed || std::abs(*parsed)>std::numeric_limits<float>::max())
        throw std::runtime_error("Invalid patch number");
    const auto value=static_cast<float>(*parsed);
    // Conversion can underflow to zero. Preserve the patch format's range
    // rejection while allowing signed zero and subnormal floats.
    const auto significand=text.substr(0,text.find_first_of("eE"));
    if(value==0 && significand.find_first_of("123456789")!=std::string_view::npos)
        throw std::runtime_error("Invalid patch number");
    return value;
}
void validate(int index,float value)
{
    if(isDisabledMidiDestination(index,value))return;
    if(index<0 || index>=129 || index==126 || !std::isfinite(value)
        || value<(index==128 ? 0 : sourceMinimum(index))
        || value>(index==128 ? 1 : sourceMaximum(index)))
        throw std::runtime_error("Patch value is outside the supported parameter range");
}

struct PatchDials
{
    std::array<bool,129> seen{};
    void read(ContinuousPatch& patch,int index,float value)
    {
        validate(index,value);
        if(seen[index])throw std::runtime_error("Duplicate patch parameter");
        patch.values[index]=value;seen[index]=true;
    }
    void finish(ContinuousPatch& patch) const
    {
        // Complete snapshots avoid defaults changing the sound in future releases.
        for(int i=0;i<129;++i)if(i!=126 && !seen[i])throw std::runtime_error("Incomplete Synth1X patch");
        patch.values[126]=113;
        if(patch.name.empty())patch.name="Untitled";
    }
};

void validateHeader(const std::string& line)
{
    const auto equals=line.find('=');
    if(line.find_first_of("\r\n")!=std::string::npos || equals==std::string::npos || equals==0
        || line.front()=='#' || line.front()==';' || line.substr(0,equals)=="ver" || line.substr(0,equals)=="name")
        throw std::runtime_error("Invalid opaque patch header");
}
}
bool isContinuousPatch(std::string_view text)
{
    std::istringstream input{std::string(text)};
    for(std::string line;std::getline(input,line);)
    {
        line=trimPatchLine(line);
        if(line.starts_with("ver="))
        {
            const auto token=trimPatchLine(line.substr(4));int version=0;
            const auto parsed=std::from_chars(token.data(),token.data()+token.size(),version);
            return parsed.ec==std::errc{} && parsed.ptr==token.data()+token.size()
                && version==currentPatchFormatVersion;
        }
    }
    return false;
}
ContinuousPatch parseContinuousPatch(std::string_view text)
{
    ContinuousPatch patch;patch.metadata=readPatchMetadata(text);PatchDials dials;
    std::istringstream input{std::string(text)};bool header=false,first=true,named=false;
    for(std::string line;std::getline(input,line);)
    {
        // A quoted name is metadata, so comment markers inside it are literal.
        const auto start=line.find_first_not_of(" \t\r");
        if(start!=std::string::npos && line.substr(start).starts_with("name="))
        {
            if(!header || named)throw std::runtime_error("Invalid patch name header");
            std::istringstream name(line.substr(start+5));
            name>>std::ws;if(name.peek()!='\"')throw std::runtime_error("Patch name must be quoted");
            if(!(name>>std::quoted(patch.name)) || !(name>>std::ws).eof())throw std::runtime_error("Invalid patch name");
            named=true;continue;
        }
        line=trimPatchLine(line);if(line.empty())continue;
        if(first && !line.starts_with("ver=")) {patch.name=line;first=false;continue;}
        first=false;
        if(line.starts_with("ver="))
        {
            if(header || number<int>(trimPatchLine(line.substr(4)))!=currentPatchFormatVersion)
                throw std::runtime_error("Unsupported or duplicate patch version");
            header=true;continue;
        }
        if(header && line.find('=')!=std::string::npos)continue;
        const auto comma=line.find(',');
        if(!header || comma==std::string::npos)throw std::runtime_error("Malformed Synth1X patch entry");
        const int index=number<int>(trimPatchLine(line.substr(0,comma)));
        const float value=number<float>(trimPatchLine(line.substr(comma+1)));
        dials.read(patch,index,value);
    }
    if(!header)throw std::runtime_error("Missing Synth1X patch version");
    dials.finish(patch);
    return patch;
}
std::string formatContinuousPatch(const ContinuousPatch& patch)
{
    if(patch.name.find_first_of("\r\n")!=std::string::npos)
        throw std::runtime_error("Patch name contains unsupported characters");
    std::ostringstream out;out.imbue(std::locale::classic());
    out<<std::setprecision(std::numeric_limits<float>::max_digits10);
    out<<"ver="<<currentPatchFormatVersion<<"\nname="<<std::quoted(patch.name.empty() ? "Untitled" : patch.name)<<'\n';
    for(const auto& line:patch.metadata)
    {
        validateHeader(line);
        out<<line<<'\n';
    }
    for(int i=0;i<129;++i)if(i!=126){validate(i,patch.values[i]);out<<i<<','<<patch.values[i]<<'\n';}
    return out.str();
}

bool isXmlPatch(std::string_view text)
{
    if(text.starts_with("\xef\xbb\xbf"))text.remove_prefix(3);
    const auto start=text.find_first_not_of(" \t\r\n");
    if(start==text.npos || text[start]!='<')return false;
    text.remove_prefix(start);
    // Reserve XML declarations and markup, but allow titles such as <!Lead!>.
    if(text.starts_with("<?xml") || text.starts_with("<!--") || text.starts_with("<!DOCTYPE") ||
       text.starts_with("<![CDATA[") || text.starts_with("<Synth1XPatch"))return true;
    // A legacy title may start with '<', e.g. "<Lead>". Require evidence
    // of a line-based patch before treating apparent markup as a title.
    for(auto end=text.find('\n');end!=text.npos;end=text.find('\n'))
    {
        text.remove_prefix(end+1);
        const auto line=trimPatchLine(text.substr(0,text.find('\n')));
        if(line.empty())continue;
        if(line.starts_with("ver="))return false;
        if(line.starts_with('<'))return true;
        if(line.find('=')!=line.npos)continue;
        return line.find(',')==line.npos || line.find_first_of("0123456789")!=0;
    }
    return true;
}

namespace
{
bool xmlCharacter(unsigned code)
{
    return code==9 || code==10 || code==13 || (code>=32 && code<=0xd7ff) ||
        (code>=0xe000 && code<=0xfffd) || (code>=0x10000 && code<=0x10ffff);
}

// tinyxml2 accepts arbitrary bytes and can decode a character reference
// to a NUL, truncating a field before the patch validator sees it.
void validateUtf8(std::string_view text)
{
    for(std::size_t i=0;i<text.size();)
    {
        const unsigned char first=text[i++];
        const unsigned count=first<0x80 ? 0 : first<0xe0 ? 1 : first<0xf0 ? 2 : 3;
        if((first>=0x80 && first<0xc2) || first>0xf4 || count>text.size()-i)
            throw std::runtime_error("Invalid UTF-8 patch text");
        unsigned code=count ? first & (0x3f >> count) : first;
        for(unsigned n=0;n<count;++n)
        {
            const unsigned char next=text[i++];
            if((next & 0xc0)!=0x80)throw std::runtime_error("Invalid UTF-8 patch text");
            code=(code<<6) | (next & 0x3f);
        }
        if((count==2 && code<0x800) || (count==3 && code<0x10000) || !xmlCharacter(code))
            throw std::runtime_error("Invalid XML patch character");
    }
}

void validateEntities(std::string_view text)
{
    for(auto pos=text.find_first_of("<&");pos!=text.npos;pos=text.find_first_of("<&",pos+1))
    {
        const auto rest=text.substr(pos);
        if(rest.starts_with("<!--") || rest.starts_with("<![CDATA["))
        {
            pos=text.find(rest.starts_with("<!--") ? "-->" : "]]>",pos+4);
            if(pos==text.npos)throw std::runtime_error("Unterminated XML comment or CDATA");
            continue;
        }
        if(text[pos]!='&')continue;
        const auto end=text.find(';',pos);
        if(end==text.npos)throw std::runtime_error("Missing XML entity terminator");
        const auto entity=text.substr(pos+1,end-pos-1);
        if(entity=="amp" || entity=="lt" || entity=="gt" || entity=="quot" || entity=="apos")continue;
        if(!entity.starts_with('#'))throw std::runtime_error("Unknown XML patch entity");
        const bool hex=entity.starts_with("#x");
        const auto digits=entity.substr(hex ? 2 : 1);
        unsigned code{};
        const auto result=std::from_chars(digits.data(),digits.data()+digits.size(),code,hex ? 16 : 10);
        if(digits.size()>(hex ? 6u : 7u) || result.ec!=std::errc{} ||
            result.ptr!=digits.data()+digits.size() || !xmlCharacter(code))
            throw std::runtime_error("Invalid XML character reference");
    }
}

void validateDeclaration(const char* declaration)
{
    // tinyxml2 exposes the declaration as an opaque string.
    tinyxml2::XMLDocument doc;
    const auto tag="<"+std::string(declaration)+"/>";
    if(doc.Parse(tag.c_str())!=tinyxml2::XML_SUCCESS || !doc.RootElement() ||
       std::string_view(doc.RootElement()->Name())!="xml" || !doc.RootElement()->Attribute("version","1.0"))
        throw std::runtime_error("Unsupported XML declaration");
    const auto* encoding=doc.RootElement()->Attribute("encoding");
    if(encoding && std::string_view(encoding)!="UTF-8" && std::string_view(encoding)!="utf-8")
        throw std::runtime_error("XML patches require UTF-8");
}

template<class Visit>
void visitElements(const tinyxml2::XMLNode& parent,Visit visit)
{
    for(auto* node=parent.FirstChild();node;node=node->NextSibling())
    {
        if(node->ToComment())continue;
        if(node->ToDeclaration() && parent.ToDocument() && node==parent.FirstChild())
        {
            validateDeclaration(node->Value());
            continue;
        }
        if(!node->ToElement())throw std::runtime_error("Unexpected XML patch content");
        visit(*node->ToElement());
    }
}

void validateXmlHeader(const std::string& line)
{
    validateHeader(line);
    // The state codec trims whitespace and strips comments. Do not let a
    // header become a reserved field or a dial when converted to that format.
    if(line.front()==' ' || line.front()=='\t' || line.find_first_of("#;")<line.find('='))
        throw std::runtime_error("Invalid XML patch header");
}

void readMetadata(const tinyxml2::XMLElement& metadata,ContinuousPatch& patch)
{
    bool named=false;
    visitElements(metadata,[&](const tinyxml2::XMLElement& field)
    {
        const auto* child=field.FirstChild();
        if(field.FirstAttribute() || (child && (!child->ToText() || child->NextSibling())))
            throw std::runtime_error("Expected plain text patch metadata");
        const std::string value=child ? child->Value() : "";
        if(value.find_first_of("\r\n")!=value.npos)throw std::runtime_error("Multiline patch metadata");
        const std::string_view tag=field.Name();
        if(tag=="Name" && !named) {patch.name=value;named=true;return;}
        if(tag=="Author")patch.metadata.push_back("author="+value);
        else if(tag=="Color")patch.metadata.push_back("color="+value);
        else if(tag=="Header")patch.metadata.push_back(value);
        else throw std::runtime_error("Invalid or duplicate XML patch metadata field");
        validateXmlHeader(patch.metadata.back());
    });
}

bool hasTwoAttributes(const tinyxml2::XMLElement& element)
{
    const auto* first=element.FirstAttribute();
    return first && first->Next() && !first->Next()->Next();
}

ContinuousPatch readXmlPatch(std::string_view text,tinyxml2::XMLDocument& doc)
{
    validateUtf8(text);
    validateEntities(text);
    if(doc.Parse(text.data(),text.size())!=tinyxml2::XML_SUCCESS)
        throw std::runtime_error("Malformed Synth1X XML patch");
    const auto* root=doc.RootElement();
    if(!root || std::string_view(root->Name())!="Synth1XPatch" || !hasTwoAttributes(*root) ||
        !root->Attribute("schemaVersion","1") || !root->Attribute("patchFormat",std::to_string(currentPatchFormatVersion).c_str()))
        throw std::runtime_error("Unsupported Synth1X XML patch format");
    visitElements(doc,[&](const auto& node)
    {
        if(&node!=root)throw std::runtime_error("Multiple XML patch roots");
    });
    const auto* metadata=root->FirstChildElement("Metadata");
    const auto* dials=root->FirstChildElement("Dials");
    if(!metadata || !dials)throw std::runtime_error("Missing XML patch metadata or dials");
    visitElements(*root,[&](const auto& node)
    {
        if(node.FirstAttribute() || (&node!=metadata && &node!=dials))
            throw std::runtime_error("Unexpected XML patch section");
    });

    ContinuousPatch patch;
    readMetadata(*metadata,patch);
    PatchDials values;
    visitElements(*dials,[&](const tinyxml2::XMLElement& item)
    {
        const auto* id=item.Attribute("id");
        const auto* value=item.Attribute("value");
        if(std::string_view(item.Name())!="Param" || !id || !value || !hasTwoAttributes(item) || item.FirstChild())
            throw std::runtime_error("Malformed XML patch parameter");
        values.read(patch,number<int>(id),number<float>(value));
    });
    values.finish(patch);
    return patch;
}
}

ContinuousPatch parseXmlPatch(std::string_view text)
{
    tinyxml2::XMLDocument doc(true,tinyxml2::PEDANTIC_WHITESPACE);
    return readXmlPatch(text,doc);
}

std::string formatXmlPatch(const ContinuousPatch& patch)
{
    tinyxml2::XMLPrinter out;
    out.PushDeclaration("xml version=\"1.0\" encoding=\"UTF-8\"");
    out.OpenElement("Synth1XPatch");
    out.PushAttribute("schemaVersion",1);
    out.PushAttribute("patchFormat",currentPatchFormatVersion);
    out.OpenElement("Metadata");
    const auto field=[&](const char* tag,const std::string& value)
    {
        validateUtf8(value);
        if(value.find_first_of("\r\n")!=value.npos)throw std::runtime_error("Multiline patch metadata");
        out.OpenElement(tag);out.PushText(value.c_str());out.CloseElement();
    };
    field("Name",patch.name.empty() ? "Untitled" : patch.name);
    for(const auto& line:patch.metadata)
    {
        validateXmlHeader(line);
        if(line.starts_with("author="))field("Author",line.substr(7));
        else if(line.starts_with("color="))field("Color",line.substr(6));
        else field("Header",line);
    }
    out.CloseElement();
    out.OpenElement("Dials");
    std::ostringstream value;
    value.imbue(std::locale::classic());
    value<<std::setprecision(std::numeric_limits<float>::max_digits10);
    for(int i=0;i<129;++i)if(i!=126)
    {
        validate(i,patch.values[i]);
        value.str("");value<<patch.values[i];
        out.OpenElement("Param");
        out.PushAttribute("id",i);
        out.PushAttribute("value",value.str().c_str());
        out.CloseElement();
    }
    out.CloseElement();
    out.CloseElement();
    return out.CStr();
}

std::string renamePatchTitle(std::string_view original,const std::string& newName)
{
    validateUtf8(newName);
    if(newName.find_first_not_of(" \t")==newName.npos || newName.find_first_of("\r\n")!=newName.npos)
        throw std::runtime_error("Enter a non-empty, single-line patch name.");

    if(isXmlPatch(original))
    {
        tinyxml2::XMLDocument doc(true,tinyxml2::PEDANTIC_WHITESPACE);
        readXmlPatch(original,doc);
        auto* metadata=doc.RootElement()->FirstChildElement("Metadata");
        auto* name=metadata->FirstChildElement("Name");
        if(!name)name=metadata->InsertNewChildElement("Name");
        name->DeleteChildren(); // Replace even a CDATA name with escaped text.
        name->SetText(newName.c_str());
        tinyxml2::XMLPrinter out;
        doc.Print(&out);
        return out.CStr();
    }

    // Splice the title only. Preserve sparse legacy entries, comments, line
    // endings and the spelling of fractional version 200 dials.
    const bool continuous=isContinuousPatch(original);
    if(continuous)parseContinuousPatch(original);
    std::string result(original);
    const auto newline=original.find("\r\n")!=original.npos ? "\r\n" : "\n";
    std::size_t versionEnd=0, bareTitle=0, bareLength=0;
    std::ostringstream quoted;
    quoted<<"name="<<std::quoted(newName);
    for(std::size_t next=0;next<original.size();)
    {
        const auto start=next;
        const auto end=original.find('\n',start);
        next=end==original.npos ? original.size() : end+1;
        const auto line=original.substr(start,end-start);
        const auto token=trimPatchLine(line);
        if(token.empty())continue;
        const auto indent=line.find_first_not_of(" \t\r");
        const auto offset=start+indent;
        if(!continuous)
        {
            const auto source=parsePatchDocument(original);
            if(hasPatchTitle(original))result.replace(offset,token.size(),newName);
            else if(source.version())result.insert(offset,newName+newline);
            else // A new title changes the inferred version of headerless dial data.
                throw std::runtime_error("This patch has no title or version. Use Save as.");
            if(isXmlPatch(result) || !hasPatchTitle(result) || parsePatchDocument(result).name!=newName)
                throw std::runtime_error("This name cannot be used in a Synth1 patch. Use Save as.");
            return result;
        }
        if(token.starts_with("ver="))versionEnd=next;
        else if(token.starts_with("name="))
        {
            result.replace(offset,line.rfind('"')-indent+1,quoted.str());
            versionEnd=0;
            break;
        }
        else if(!versionEnd)
        {
            bareTitle=offset;
            bareLength=token.size();
        }
    }
    if(!continuous)throw std::runtime_error("Cannot rename an empty patch.");
    if(versionEnd)result.insert(versionEnd,quoted.str()+newline);
    if(bareLength)result.erase(bareTitle,bareLength);
    return result;
}
}
