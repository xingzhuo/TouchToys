#pragma once
#include "multi_touch.h"
#include <array>
#include <vector>
#include <limits>
namespace touchtoys::input {
struct ShapePoint { double x{},y{}; };
using Stroke=std::vector<ShapePoint>;
using ShapePaths=std::vector<Stroke>;
inline double Distance(ShapePoint a,ShapePoint b) noexcept {return std::hypot(a.x-b.x,a.y-b.y);}
inline double Length(const Stroke& p) noexcept {
    double total=0; for(size_t i=1;i<p.size();++i) total+=Distance(p[i-1],p[i]); return total;
}
using NormalizedStroke=std::array<ShapePoint,64>;
inline std::optional<NormalizedStroke> NormalizeStroke(const Stroke& p) {
    if(p.size()<2 || p.size()>4096) return {};
    for(auto pt:p) if(!std::isfinite(pt.x)||!std::isfinite(pt.y)) return {};
    const double length=Length(p);
    if(!std::isfinite(length)||length<1) return {};
    NormalizedStroke out{};
    double walked=0; size_t segment=1;
    for(size_t i=0;i<out.size();++i) {
        const double target=length*i/63.;
        while(segment<p.size()-1 && walked+Distance(p[segment-1],p[segment])<target) {
            walked+=Distance(p[segment-1],p[segment]); ++segment;
        }
        auto a=p[segment-1],b=p[segment];
        const double d=Distance(a,b),t=d>0?std::clamp((target-walked)/d,0.,1.):0.;
        out[i]={a.x+(b.x-a.x)*t,a.y+(b.y-a.y)*t};
    }
    double minX=out[0].x,maxX=minX,minY=out[0].y,maxY=minY,cx=0,cy=0;
    for(auto pt:out) {
        minX=(std::min)(minX,pt.x); maxX=(std::max)(maxX,pt.x);
        minY=(std::min)(minY,pt.y); maxY=(std::max)(maxY,pt.y);
        cx+=pt.x; cy+=pt.y;
    }
    double size=(std::max)(maxX-minX,maxY-minY);
    if(size<1 || !std::isfinite(size)) return {};
    cx/=64; cy/=64;
    for(auto& pt:out) pt={(pt.x-cx)/size,(pt.y-cy)/size};
    return out;
}
inline double StrokeScore(const NormalizedStroke& a,const NormalizedStroke& b) noexcept {
    double sum=0;
    for(size_t i=0;i<a.size();++i) { const double d=Distance(a[i],b[i]); sum+=d*d; }
    return std::sqrt(sum/a.size());
}
struct ShapeTemplate { int fingers{}; bool enabled{}; Stroke points; ShapePaths paths; };
struct ShapeTemplateView { int fingers; bool enabled; const Stroke& points; const ShapePaths& paths; };
inline ShapeTemplateView ViewShape(const ShapeTemplate& t)noexcept{return {t.fingers,t.enabled,t.points,t.paths};}
template<class At> inline std::optional<size_t> MatchShapeView(const Stroke& path,int fingers,size_t count,At at,double strictness=60) {
    if(Length(path)<60) return {};
    const auto sample=NormalizeStroke(path); if(!sample) return {};
    double first=std::numeric_limits<double>::infinity(),second=first;
    size_t best{};
    for(size_t i=0;i<count;++i) {
        const auto t=at(i);
        if(!t.enabled || t.fingers!=fingers || !t.paths.empty()) continue;
        const auto normalized=NormalizeStroke(t.points); if(!normalized) continue;
        const double score=StrokeScore(*sample,*normalized);
        if(score<first) {second=first;first=score;best=i;} else second=(std::min)(second,score);
    }
    if(first<=.32-.24*Accuracy(strictness) && second-first>=.035) return best;
    return {};
}
inline std::optional<size_t> MatchShape(const Stroke& path,int fingers,const std::vector<ShapeTemplate>& templates,double strictness=60) {
    return MatchShapeView(path,fingers,templates.size(),[&](size_t i){return ViewShape(templates[i]);},strictness);
}
template<class At> inline std::optional<size_t> MatchShapePathsView(const ShapePaths& paths,size_t count,At at,double strictness=60) {
    if(paths.empty() || paths.size()>5 || std::none_of(paths.begin(),paths.end(),[](auto& p){return Length(p)>=60;})) return {};
    double first=std::numeric_limits<double>::infinity(),second=first; size_t best{};
    for(size_t i=0;i<count;++i) {
        const auto t=at(i); const auto n=paths.size();
        if(!t.enabled || t.fingers!=int(n) || t.paths.size()!=n) continue;
        double scores[5][5]{};
        for(size_t a=0;a<n;++a) for(size_t b=0;b<n;++b) {
            const bool tapA=Length(paths[a])<20,tapB=Length(t.paths[b])<20;
            if(tapA!=tapB) {scores[a][b]=10;continue;}
            if(tapA) continue;
            auto x=NormalizeStroke(paths[a]),y=NormalizeStroke(t.paths[b]);
            scores[a][b]=x&&y?StrokeScore(*x,*y):10;
        }
        std::array<int,5> order{0,1,2,3,4}; double score=10;
        do {
            double worst=0;
            for(size_t j=0;j<n;++j) worst=(std::max)(worst,scores[j][order[j]]);
            score=(std::min)(score,worst);
        } while(std::next_permutation(order.begin(),order.begin()+n));
        if(score<first) {second=first;first=score;best=i;} else second=(std::min)(second,score);
    }
    if(first<=.35-.24*Accuracy(strictness) && second-first>=.035) return best;
    return {};
}
inline std::optional<size_t> MatchShapePaths(const ShapePaths& paths,const std::vector<ShapeTemplate>& templates,double strictness=60) {
    return MatchShapePathsView(paths,templates.size(),[&](size_t i){return ViewShape(templates[i]);},strictness);
}
}
