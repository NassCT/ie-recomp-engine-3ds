// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "frontend/match_marker_geometry.h"
#include <cstdio>
#include <limits>
using namespace match_markers;

int main() {
    int failures=0;
    auto check=[&](bool ok,const char *why){if(!ok) std::fprintf(stderr,"%s\n",why),++failures;};
    for (const Rect r : {Rect{0,0,320,240},Rect{20,240,240,180},Rect{680,20,280,210},
                         Rect{18,35,100,75},Rect{0,0,1280,720},Rect{45,46,16,12}}) {
        for (float scale : {.1f,.5f,1.f,2.f,8.f}) for (float fx : {-.01f,0.f,.02f,.15f,.5f,.85f,.98f,1.f,1.01f})
            for (float fy : {-.01f,0.f,.02f,.25f,.5f,.75f,1.f,1.01f}) {
                for (auto role : {Role::Mover,Role::PassTarget}) {
                    const float x=r.x+fx*r.w, y=r.y+fy*r.h;
                    auto mesh=geometry(r,x,y,scale,role);
                    check(mesh.count==0||mesh.count==(role==Role::Mover?8:24),"role mesh count");
                    if (fx<=0||fx>=1||fy<=0||fy>1) check(!mesh.count,"outside anchor omitted");
                    bool black=false,white=false;
                    for (int i=0;i<mesh.count;++i) {
                        auto t=mesh.triangles[i];
                        white|=t.white;black|=!t.white;
                        for (auto p:t.p)
                            check(std::isfinite(p.x)&&std::isfinite(p.y)&&p.x>=r.x-.001f&&p.x<=r.x+r.w+.001f&&
                                  p.y>=r.y-.001f&&p.y<=r.y+r.h+.001f&&p.y<=y+.001f,"clip and anchor bounds");
                    }
                    if(mesh.count)check(white&&black,"both contrast layers");
                }
            }
    }
    const Rect r{10,20,320,240};
    check(geometry(r,170,140,1,Role::Mover).count==8,"visible chevron");
    check(geometry(r,170,140,1,Role::PassTarget).count==24,"visible hollow diamond");
    check(!geometry(r,std::numeric_limits<float>::quiet_NaN(),140,1,Role::Mover).count,"invalid coordinate");
    check(!geometry(r,170,140,0,Role::Mover).count,"invalid scale");
    check(!geometry({10,20,0,20},170,140,1,Role::Mover).count,"invalid clip");
    if(!failures)std::puts("ok");
    return failures?1:0;
}
