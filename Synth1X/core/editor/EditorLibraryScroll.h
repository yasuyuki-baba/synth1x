#pragma once
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>

namespace synth1x::editor
{
inline double editorLibraryScrollLimit(std::size_t count,std::size_t rows)
{
    return count>rows ? static_cast<double>(count-rows) : 0.;
}
inline double editorLibraryScrollOffset(std::size_t count,std::size_t rows,double offset)
{
    return std::clamp(offset,0.,editorLibraryScrollLimit(count,rows));
}
// A touch remains a tap until it leaves the slop area. Once dragging,
// returning to the start must not activate a row.
struct EditorLibrarySwipe
{
    EditorLibrarySwipe(float x,float y) : startX(x),startY(y),lastY(y) {}
    bool isTap(float x,float y) const { return !dragging && !outsideSlop(x,y); }
    std::optional<double> move(float x,float y,double offset,double rowHeight)
    {
        if(!dragging && !outsideSlop(x,y))return {};
        dragging=true;
        const double next=offset+(lastY-y)/rowHeight;
        lastY=y;
        return next;
    }

private:
    static constexpr float slop=8.f;
    const float startX,startY;
    float lastY;
    bool dragging=false;
    bool outsideSlop(float x,float y) const
    {
        return std::max(std::abs(x-startX),std::abs(y-startY))>slop;
    }
};

inline double editorLibraryReveal(std::size_t count,std::size_t rows,double offset,std::size_t candidate)
{
    if(candidate<offset)offset=static_cast<double>(candidate);
    else if(candidate+1>offset+rows)offset=static_cast<double>(candidate+1)-rows;
    return editorLibraryScrollOffset(count,rows,offset);
}
}
