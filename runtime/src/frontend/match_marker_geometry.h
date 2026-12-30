// Colour-independent geometry for the two existing button-play indicators.
// Only their already-known screen coordinates are used; no game reads here.
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once
#include <algorithm>
#include <array>
#include <cmath>

namespace match_markers {
enum class Role { Mover, PassTarget };
struct Point { float x=0, y=0; };
struct Rect { float x=0, y=0, w=0, h=0; };
struct Triangle { Point p[3]; bool white=false; };
struct Mesh {
    std::array<Triangle,24> triangles{};
    int count=0;
};

// Anchored above the native marker's player, never moved to an unrelated
// screen edge. Shrink within its own picture or skip an unreadably small/
// off-screen marker. The normal renderer and its size remain unchanged.
inline Mesh geometry(Rect clip, float x, float tip, float scale, Role role) {
    Mesh mesh;
    if (!(clip.w > 0 && clip.h > 0 && scale > 0) ||
        !std::isfinite(x) || !std::isfinite(tip) || !std::isfinite(scale) ||
        !std::isfinite(clip.x) || !std::isfinite(clip.y) ||
        !std::isfinite(clip.w) || !std::isfinite(clip.h) ||
        tip > clip.y + clip.h) return mesh;
    const float s=std::min({std::max(5.f,scale*6.5f),std::min(clip.w,clip.h)*.08f,
                            x-clip.x,clip.x+clip.w-x,(tip-clip.y)*.5f});
    if (s < 3.f) return mesh;
    auto tri=[&](Point a,Point b,Point c,bool white){mesh.triangles[mesh.count++]={{a,b,c},white};};
    auto quad=[&](Point a,Point b,Point c,Point d,bool white){tri(a,b,c,white);tri(a,c,d,white);};
    if (role == Role::Mover) {
        // A broad downward chevron, black surround and white inside.
        auto chevron=[&](float size,float y,bool white) {
            const Point a{x-size,y-1.7f*size},b{x-.45f*size,y-1.7f*size},
                        c{x,y-.7f*size},d{x+.45f*size,y-1.7f*size},
                        e{x+size,y-1.7f*size},f{x,y};
            quad(a,b,c,f,white); quad(c,d,e,f,white);
        };
        chevron(s,tip,false);
        chevron(.78f*s,tip-.13f*s,true);
    } else {
        // A hollow diamond. A black/white/black ring, not a second arrow
        // distinguished only by colour. The centre remains transparent.
        const float y=tip-s;
        auto vertices=[&](float r) {
            return std::array<Point,4>{{{x,y-r},{x+r,y},{x,y+r},{x-r,y}}};
        };
        auto ring=[&](float outer,float inner,bool white) {
            const auto o=vertices(outer*s),i=vertices(inner*s);
            for (int n=0;n<4;++n) { const int next=(n+1)%4; quad(o[n],o[next],i[next],i[n],white); }
        };
        ring(1.f,.82f,false);
        ring(.82f,.48f,true);
        ring(.48f,.33f,false);
    }
    return mesh;
}
} // namespace match_markers
