// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
// Game-free, cached navy glass artwork for the phone's real hit targets.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace frontend::phone_skin {
enum class Shape { Round, Pill, Cross };
enum class Tone { Blue, Green, Red, Sky, Gold };
using Rgb = std::array<float, 3>;
inline constexpr Rgb colour(Tone t) {
    switch (t) {
    case Tone::Green: return {95,211,95};
    case Tone::Red: return {255,90,90};
    case Tone::Sky: return {79,163,255};
    case Tone::Gold: return {255,204,51};
    default: return {150,205,255};
    }
}
inline Rgb mix(Rgb a, Rgb b, float t) {
    for (int i = 0; i < 3; ++i) a[i] += (b[i] - a[i]) * t;
    return a;
}
// The existing accessibility high-contrast setting: neutral dark body,
// white label and outline. Pressing widens the outline, no hue required.
struct ContrastInk {
    static constexpr int body = 8, ink = 255;
    static constexpr float edge_width(bool held) { return held ? 8.0f : 4.0f; }
};
struct Image { int w = 0, h = 0; std::vector<uint8_t> rgba; };
inline Image paint(Shape shape, Tone tone, bool held, bool contrast = false) {
    constexpr int h = 128;
    const int w = shape == Shape::Pill ? 256 : h;
    Image image{w,h,std::vector<uint8_t>(size_t(w)*h*4)};
    const Rgb accent = colour(tone);
    const Rgb top = held ? mix({18,69,150}, accent, .52f) : mix({26,46,98}, accent, .14f);
    const Rgb bottom = held ? mix({6,20,55},accent,.28f) : Rgb{6,14,40};
    const Rgb edge = mix(accent,{232,246,255},held?.45f:.14f);
    for (int y=0;y<h;++y) for (int x=0;x<w;++x) {
        const float px=std::abs(x+.5f-w*.5f), py=std::abs(y+.5f-h*.5f);
        const float r=h*.5f-1.0f;
        float d;
        if(shape==Shape::Round) d=std::hypot(px,py)-r;
        else if(shape==Shape::Pill) d=std::hypot(std::max(0.0f,px-(w-h)*.5f),py)-r;
        else {
            // Union of two rounded rectangles: no internal alpha seams.
            auto box=[&](float a,float b){const float qx=px-a+4,qy=py-b+4;
              return std::hypot(std::max(0.0f,qx),std::max(0.0f,qy))+std::min(std::max(qx,qy),0.0f)-4;};
            d=std::min(box(r,r*.39f),box(r*.39f,r));
        }
        const float coverage=std::clamp(.65f-d,0.0f,1.0f);
        if (contrast) {
            // Same coverage, no gradients. Keep the requested render alpha
            // (configured opacity and autohide), with a stronger held border.
            const float edge=std::clamp(d+ContrastInk::edge_width(held),0.0f,1.0f);
            const uint8_t v=uint8_t(ContrastInk::body+(ContrastInk::ink-ContrastInk::body)*edge);
            uint8_t *p=&image.rgba[(size_t(y)*w+x)*4];
            p[0]=p[1]=p[2]=v;
            p[3]=uint8_t(255*coverage);
            continue;
        }
        const float outline=std::clamp(d+3.1f,0.0f,1.0f);
        const float t=float(y)/(h-1);
        Rgb body=mix(top,bottom,t);
        // A restrained soft upper highlight, never baked game imagery.
        const float light=(1.0f-t)*(1.0f-t)*(held?.17f:.09f);
        body=mix(body,{235,245,255},light);
        const Rgb rgb=mix(body,edge,outline*(held?.85f:.66f));
        uint8_t *p=&image.rgba[(size_t(y)*w+x)*4];
        for(int i=0;i<3;++i) p[i]=uint8_t(std::clamp(rgb[i],0.0f,255.0f));
        p[3]=uint8_t(255*coverage*(held?.98f:.86f));
    }
    return image;
}
} // namespace frontend::phone_skin
