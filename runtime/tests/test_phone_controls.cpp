#include "frontend/phone_controls.h"
#include "frontend/phone_pad_skin.h"
#include "android_haptic.h"

#include <cstdlib>
#include <cstdio>

#define CHECK(condition) do { if (!(condition)) { \
    std::fprintf(stderr, "CHECK failed at %s:%d: %s\n", __FILE__, __LINE__, #condition); std::abort(); \
} } while (0)

using namespace frontend;
using namespace frontend::phone;

static Rect bounds(const phone::Button &b) { return {b.x-b.rx, b.y-b.ry, b.rx*2, b.ry*2}; }
static const phone::Button &find(const Geometry &g, Control c) {
    for (const phone::Button &b : g.buttons) if (b.control == c) return b;
    std::abort();
}
static bool within(const Rect &r, const Rect &safe) {
    constexpr float eps = .01f;
    return r.x >= safe.x-eps && r.y >= safe.y-eps && r.x+r.w <= safe.x+safe.w+eps && r.y+r.h <= safe.y+safe.h+eps;
}
static void geometry() {
    const std::pair<int,int> sizes[] = {{1080,2340},{2340,1080},{1200,1600},{1600,1200},{1280,720},{720,1280},{360,640},{640,360},{300,300}};
    for (auto [w,h] : sizes) {
        const Rect safe{float(w)*.025f,float(h)*.035f,float(w)*.94f,float(h)*.925f};
        for (auto a : {Arrangement::Auto, Arrangement::Stacked, Arrangement::SideBySide}) {
            for (bool visible : {true,false}) for (bool swap : {true,false}) {
                for (float bw : {320.f, 428.f, 560.f}) for (float scale : {.5f, 1.f, 2.f}) {
                    const auto g = make_layout(float(w),float(h),safe,400,bw,a,visible,swap,scale);
                    CHECK(g.screens.shown[0] && g.screens.shown[1]);
                    for (int i=0;i<2;++i) {
                        auto r=g.screens.rect[i];
                        CHECK(r.w>0 && r.h>0 && within(r,safe));
                        CHECK(std::abs(r.w/r.h-g.screens.src[i].w/240.f)<.001f);
                    }
                    CHECK(!rects_overlap(g.screens.rect[0],g.screens.rect[1]));
                    for (size_t i=0;i<g.buttons.size();++i) {
                        const auto r=bounds(g.buttons[i]);
                        CHECK(within(r,safe));
                        CHECK(!rects_overlap(r,g.screens.rect[0]));
                        CHECK(!rects_overlap(r,g.screens.rect[1]));
                        for (size_t j=0;j<i;++j) CHECK(!rects_overlap(r,bounds(g.buttons[j])));
                    }
                    CHECK(g.buttons.size()==(visible?size_t(Control::Count):1u));
                }
            }
        }
    }
}
static void page_finger() {
    using Does = PageFinger::Does;
    PageFinger f;
    CHECK(f.drawn(false)); // none: nothing is lit
    f.down(100, 100);
    CHECK(!f.drawn(false) && f.move(104, 97, 10, 30) == 0 && f.does == Does::Tap); // still a click
    CHECK(f.move(104, 60, 10, 30) == 0 && f.does == Does::Ask && f.along);
    CHECK(f.move(104, 40, 10, 30) == 0); // waits for the page's answer
    CHECK(f.drawn(false) && f.does == Does::Scroll);
    CHECK(f.move(104, 40, 10, 30) == -2 && f.move(104, 41, 10, 30) == 0 && f.move(104, 9, 10, 30) == -1); // all the way, from where it was put down
    CHECK(f.move(104, 130, 10, 30) == 4); // and back, past it
    f.up();
    CHECK(f.does == Does::Away && f.move(0, 0, 10, 30) == 0 && f.does == Does::Away); // a late move of a finger that is gone
    f.down(100, 100);
    CHECK(f.move(130, 104, 10, 30) == 0 && f.does == Does::Ask && !f.along);
    CHECK(!f.drawn(true) && f.does == Does::Drag && f.move(130, 300, 10, 30) == 0); // what is carried does not move the list
}
static void size_and_visibility() {
    MenuGesture g;
    g.begin(50,50);
    CHECK(g.move(52,54,10) == Gesture::Tap);
    CHECK(g.move(51,30,10) == Gesture::Vertical);
    CHECK(g.scroll(30,40) == -.5f && g.scroll(20,40) == -.25f);
    CHECK(g.move(100,30,10) == Gesture::Vertical);
    g.begin(50,50);
    CHECK(g.move(80,51,10) == Gesture::Horizontal);
    CHECK(g.move(80,0,10) == Gesture::Horizontal);
    // Focus/background/rotation can remove a touch without sending its up.
    MenuPointer<FingerId> pointer;
    const FingerId a{1,1}, b{1,2}, other{2,1};
    CHECK(pointer.accept(a,true));
    CHECK(!pointer.accept(b,true) && !pointer.accept(other,false));
    g.begin(50,50);
    CHECK(g.move(82,51,10)==Gesture::Horizontal);
    pointer.press();
    CHECK(pointer.finish() && !pointer.finish()); // one release, no click
    CHECK(!pointer.accept(a,false) && !pointer.accept(b,true,false));
    CHECK(!pointer.accept(b,false)); // stale background motion
    CHECK(pointer.accept(b,true) && !pointer.finish()); // foreground tap not committed
    CHECK(pointer.accept(a,true));
    CHECK(!pointer.finish()); // tap lost focus: no pointer button sent
    CHECK(pointer.accept(a,true)); // reused finger ID
    g.begin(30,80);
    CHECK(g.move(31,40,10)==Gesture::Vertical);
    CHECK(!pointer.finish() && !pointer.accept(a,false)); // rotate during scroll
    CHECK(pointer.accept(other,true));
    pointer.press();
    CHECK(pointer.accept(other,false) && pointer.finish());
    CHECK(fade_alpha(0, 100, false) == 1);
    CHECK(fade_alpha(5, 100, true) == 1);
    CHECK(fade_alpha(5, 4.9f, false) == 1);
    CHECK(std::abs(fade_alpha(5, 5.15f, false) - .5f) < .001f);
    CHECK(fade_alpha(5, 5.31f, false) == 0);
    const Rect r{0,0,2340,1080};
    const auto small = make_layout(2340,1080,r,400,320,Arrangement::Auto,true,false,.5f);
    const auto large = make_layout(2340,1080,r,400,320,Arrangement::Auto,true,false,2.f);
    CHECK(find(large, Control::A).rx > find(small, Control::A).rx);
    const auto gone = make_layout(2340,1080,r,400,320,Arrangement::Auto,false,false,1.f,false);
    const auto replay = replay_buttons(gone);
    CHECK(replay.size() == 4);
    for (size_t i = 0; i < replay.size(); ++i) {
        CHECK(within(bounds(replay[i].button), r));
        for (size_t j = 0; j < i; ++j) CHECK(!rects_overlap(bounds(replay[i].button), bounds(replay[j].button)));
    }
    Pad shortcut;
    const auto rw = find(large, Control::Rewind), turbo = find(large, Control::Turbo);
    shortcut.down(large, {1,1}, rw.x, rw.y);
    CHECK(shortcut.pressed(Control::Rewind) && !shortcut.sample(large).buttons);
    shortcut.down(large, {1,2}, turbo.x, turbo.y);
    CHECK(shortcut.action() == Control::Turbo && !shortcut.sample(large).buttons);
    shortcut.up({1,1}); CHECK(!shortcut.pressed(Control::Rewind));
    const auto no_rewind = make_layout(2340,1080,r,400,320,Arrangement::Auto,true,false,1.f,true,false);
    CHECK(no_rewind.buttons.size() == size_t(Control::Count)-1);
    for (const auto &b : no_rewind.buttons) CHECK(b.control != Control::Rewind);
    CHECK(gone.buttons.empty() && gone.screens.shown[1]);
    Pad p;
    const auto bottom = gone.screens.rect[1];
    p.down(gone,{1,1},bottom.x+bottom.w*.5f,bottom.y+bottom.h*.5f);
    CHECK(p.any_held() && p.sample(gone).touching);
    p.up({1,1});
    CHECK(!p.any_held());
}
static void simultaneous_inputs() {
    const auto g = make_layout(2340,1080,{100,20,2140,1040},400,428,Arrangement::Auto,true);
    Pad p;
    const auto &c=find(g,Control::Circle), &a=find(g,Control::A), &r=find(g,Control::R), &d=find(g,Control::Dpad);
    const Rect b=g.screens.rect[1];
    p.down(g,{1,1},c.x+c.rx*.8f,c.y-c.ry*.4f);
    p.down(g,{1,2},a.x,a.y);
    p.down(g,{2,1},r.x,r.y); // same finger ID, different touch device
    p.down(g,{1,3},b.x+b.w*.5f,b.y+b.h*.5f);
    auto in=p.sample(g);
    CHECK((in.buttons & (BTN_A|BTN_R))==(BTN_A|BTN_R));
    CHECK(in.circle_x==125 && in.circle_y==62);
    CHECK(in.touching && std::abs(int(in.touch_x)-160)<=1 && std::abs(int(in.touch_y)-120)<=1);
    p.down(g,{1,4},b.x+10,b.y+10); // second stylus is ignored
    p.move({1,3},b.x-30,b.y+b.h+30); // captured stroke clamps to the bottom-left edge
    in=p.sample(g);
    CHECK(in.touching && in.touch_x==0 && in.touch_y==239);
    p.up({1,2}); p.up({2,1}); p.up({1,3});
    in=p.sample(g);
    CHECK(!in.touching && !(in.buttons&(BTN_A|BTN_R)) && in.circle_x==125);
    p.move({1,4},b.x+b.w/2,b.y+b.h/2);
    CHECK(!p.sample(g).touching);
    p.move({1,1},b.x,b.y); // a joystick finger does not turn into a stylus
    in=p.sample(g);
    CHECK(!in.touching && (in.circle_x || in.circle_y));
    p.down(g,{1,5},d.x+d.rx*.7f,d.y+d.ry*.7f);
    in=p.sample(g);
    CHECK((in.buttons & (BTN_RIGHT|BTN_DOWN)) == (BTN_RIGHT|BTN_DOWN));
    CHECK(!(in.buttons & (BTN_UP|BTN_LEFT)));
    p.move({1,5},d.x,d.y);
    CHECK(!(p.sample(g).buttons & (BTN_RIGHT|BTN_DOWN|BTN_UP|BTN_LEFT)));
    p.reset();
    in=p.sample(g); CHECK(!in.touching && !in.buttons && !in.circle_x && !in.circle_y);
}
static void tap_actions() {
    auto g=make_layout(400,800,{0,20,400,760},400,320,Arrangement::Auto,true,true);
    Pad p;
    auto a=find(g,Control::A);
    p.down(g,{1,1},a.x,a.y); p.up({1,1});
    CHECK(p.sample(g).buttons & BTN_A); // even if down and up are polled together
    CHECK(!(p.sample(g).buttons & BTN_A));
    p.down(g,{1,1},a.x,a.y); p.up({1,1},true);
    CHECK(!(p.sample(g).buttons & BTN_A));
    auto d=find(g,Control::Dpad), c=find(g,Control::Circle);
    p.down(g,{1,1},d.x+d.rx*.7f,d.y); p.up({1,1});
    CHECK(p.sample(g).buttons & BTN_RIGHT); CHECK(!(p.sample(g).buttons & BTN_RIGHT));
    p.down(g,{1,1},c.x,c.y-c.ry*.8f); p.up({1,1});
    CHECK(p.sample(g).circle_y == 125); CHECK(p.sample(g).circle_y == 0);
    auto b=g.screens.rect[1];
    p.down(g,{1,2},b.x+b.w/4,b.y+b.h/4); p.up({1,2});
    auto in=p.sample(g); CHECK(in.touching && std::abs(int(in.touch_x)-80)<=1 && std::abs(int(in.touch_y)-60)<=1);
    CHECK(!p.sample(g).touching);
    p.down(g,{1,2},b.x+b.w/4,b.y+b.h/4); p.up({1,2},true);
    CHECK(!p.sample(g).touching);
    for (Control c : {Control::Menu,Control::Layout,Control::FastForward,Control::Hide}) {
        const auto button=find(g,c);
        p.down(g,{1,3},button.x,button.y);
        CHECK(p.action()==c); CHECK(!p.action()); CHECK(!p.sample(g).buttons);
        p.up({1,3});
    }
    g=make_layout(400,800,{0,20,400,760},400,320,Arrangement::Auto,false);
    auto hide=find(g,Control::Hide);
    p.down(g,{1,4},hide.x,hide.y); CHECK(p.action()==Control::Hide);
}
static void left_handed_controls() {
    const std::pair<int,int> sizes[]={{1080,2340},{2340,1080},{1200,1600},{1600,1200},{360,640},{640,360},{300,300}};
    for (auto [w,h]:sizes) {
        const Rect safe{w*.031f,h*.043f,w*.913f,h*.925f};
        for(auto arrangement:{Arrangement::Auto,Arrangement::Stacked,Arrangement::SideBySide})
            for(bool swap:{false,true}) for(float scale:{.5f,1.f,2.f}) for(float bw:{320.f,560.f}) {
                const auto normal=make_layout(float(w),float(h),safe,400,bw,arrangement,true,swap,scale,true,true,false);
                const auto left=make_layout(float(w),float(h),safe,400,bw,arrangement,true,swap,scale,true,true,true);
                CHECK(left.buttons.size()==normal.buttons.size());
                for(int i=0;i<2;++i) {
                    const auto a=left.screens.rect[i],b=normal.screens.rect[i];
                    CHECK(a.x==b.x && a.y==b.y && a.w==b.w && a.h==b.h);
                    CHECK(left.screens.src[i].w==normal.screens.src[i].w && left.screens.shown[i]==normal.screens.shown[i]);
                }
                for(size_t i=0;i<left.buttons.size();++i) {
                    const auto& b=left.buttons[i];
                    CHECK(within(bounds(b),safe));
                    CHECK(!rects_overlap(bounds(b),left.screens.rect[0]) && !rects_overlap(bounds(b),left.screens.rect[1]));
                    for(size_t j=0;j<i;++j) CHECK(!rects_overlap(bounds(b),bounds(left.buttons[j])));
                    CHECK(std::any_of(normal.buttons.begin(),normal.buttons.end(),[&](const phone::Button &old) {
                        return b.shape==old.shape && std::abs(b.x-(2*safe.x+safe.w-old.x))<.02f &&
                               std::abs(b.y-old.y)<.02f && std::abs(b.rx-old.rx)<.02f && std::abs(b.ry-old.ry)<.02f;
                    }));
                }
                const auto c=find(left,Control::Circle), d=find(left,Control::Dpad), a=find(left,Control::A), y=find(left,Control::Y);
                CHECK(c.x>safe.x+safe.w*.5f && d.x>safe.x+safe.w*.5f && a.x<d.x && a.x>y.x);
                CHECK(find(left,Control::L).x<find(left,Control::R).x && find(left,Control::Select).x<find(left,Control::Start).x);
                const auto r=left.screens.rect[1];
                Pad original, p;
                original.down(normal,{2,1},r.x+r.w*.28f,r.y+r.h*.63f);
                const auto expected=original.sample(normal);
                CHECK(expected.touching);
                p.down(left,{1,1},c.x+c.rx*.55f,c.y);
                p.down(left,{1,2},a.x,a.y);
                p.down(left,{2,1},r.x+r.w*.28f,r.y+r.h*.63f);
                auto in=p.sample(left);
                CHECK((in.buttons&BTN_A) && in.circle_x>0 && in.touching &&
                       in.touch_x==expected.touch_x && in.touch_y==expected.touch_y);
                p.move({1,1},c.x-c.rx*.55f,c.y);
                in=p.sample(left); CHECK(in.circle_x<0 && (in.buttons&BTN_A) && in.touching);
                p.reset(); in=p.sample(left);
                CHECK(!in.buttons && !in.circle_x && !in.touching);
                p.down(left,{1,3},d.x+d.rx*.7f,d.y);
                CHECK(p.sample(left).buttons&BTN_RIGHT);
                p.up({1,3});
                CHECK(!(p.sample(left).buttons&BTN_RIGHT));
                const auto hidden=make_layout(float(w),float(h),safe,400,bw,arrangement,false,swap,scale,true,true,true);
                const auto n_hidden=make_layout(float(w),float(h),safe,400,bw,arrangement,false,swap,scale,true,true,false);
                CHECK(hidden.buttons.size()==1 && hidden.buttons[0].x<safe.x+safe.w*.5f);
                CHECK(std::abs(hidden.buttons[0].x-(2*safe.x+safe.w-n_hidden.buttons[0].x))<.02f);
                for(int i=0;i<2;++i) CHECK(hidden.screens.rect[i].x==n_hidden.screens.rect[i].x &&
                    hidden.screens.rect[i].y==n_hidden.screens.rect[i].y && hidden.screens.rect[i].w==n_hidden.screens.rect[i].w &&
                    hidden.screens.rect[i].h==n_hidden.screens.rect[i].h);
            }
    }
}
static void skin_art() {
    namespace art=frontend::phone_skin;
    for (auto shape:{art::Shape::Round,art::Shape::Pill,art::Shape::Cross})
        for(auto tone:{art::Tone::Blue,art::Tone::Green,art::Tone::Red,art::Tone::Sky,art::Tone::Gold}) {
            const auto normal=art::paint(shape,tone,false), held=art::paint(shape,tone,true);
            CHECK(normal.rgba.size()==size_t(normal.w*normal.h*4));
            const auto alpha=[&](const art::Image &im,int x,int y){return im.rgba[(size_t(y)*im.w+x)*4+3];};
            CHECK(alpha(normal,0,0)==0 && alpha(held,normal.w-1,normal.h-1)==0);
            CHECK(alpha(normal,normal.w/2,normal.h/2)>200 && alpha(held,normal.w/2,normal.h/2)>alpha(normal,normal.w/2,normal.h/2));
            CHECK(normal.rgba != held.rgba);
            // Smooth, bounded edge coverage; a translucent shape never has internal overlaps.
            bool antialiased=false;
            for(size_t i=3;i<normal.rgba.size();i+=4) antialiased|=normal.rgba[i]>0 && normal.rgba[i]<100;
            CHECK(antialiased);
            if(shape==art::Shape::Cross) {
                CHECK(alpha(normal,normal.w/2,normal.h/8)>200);
                CHECK(alpha(normal,normal.w/8,normal.h/2)>200);
                CHECK(alpha(normal,normal.w/8,normal.h/8)==0);
            }
        }
}
static void high_contrast_skin() {
    using frontend::phone_skin::Image;
    using frontend::phone_skin::Tone;
    using frontend::phone_skin::ContrastInk;
    using frontend::phone_skin::paint;
    using SkinShape = frontend::phone_skin::Shape;
    auto bright = [](const Image& image) {
        size_t count = 0;
        for (size_t i=0;i<image.rgba.size();i+=4)
            if (image.rgba[i]>220 && image.rgba[i+3]>200) ++count;
        return count;
    };
    for (auto shape : {SkinShape::Round,SkinShape::Pill,SkinShape::Cross}) {
        const auto neutral = paint(shape,Tone::Blue,false,true);
        const auto held = paint(shape,Tone::Blue,true,true);
        CHECK(neutral.w==held.w && neutral.h==held.h);
        CHECK(bright(neutral)>0 && bright(held)>bright(neutral)*1.5f);
        for (bool pressed : {false,true}) for (auto tone : {Tone::Blue,Tone::Green,Tone::Red,Tone::Sky,Tone::Gold}) {
            const auto normal=paint(shape,tone,pressed);
            const auto explicit_normal=paint(shape,tone,pressed,false);
            CHECK(normal.rgba==explicit_normal.rgba);
            const auto high=paint(shape,tone,pressed,true);
            CHECK(high.rgba==(pressed?held:neutral).rgba && high.w==normal.w && high.h==normal.h);
            const size_t middle=(size_t(high.h/2)*high.w+high.w/2)*4;
            CHECK(high.rgba[middle]==ContrastInk::body && high.rgba[middle+3]==255);
            for (size_t i=0;i<high.rgba.size();i+=4) {
                CHECK(high.rgba[i]==high.rgba[i+1] && high.rgba[i]==high.rgba[i+2]);
                // No new occupied target: completely transparent outside the
                // same analytic shape, barring a rounded one-alpha edge pixel.
                if (normal.rgba[i+3]==0) CHECK(high.rgba[i+3]<=1);
            }
        }
    }
    auto linear=[](float v){return v<=.04045f?v/12.92f:std::pow((v+.055f)/1.055f,2.4f);};
    auto luma=[&](const std::array<float,3>&v){return .2126f*linear(v[0])+.7152f*linear(v[1])+.0722f*linear(v[2]);};
    auto blend=[](float v,std::array<float,3> behind){for(float& x:behind)x=v/255.f*.6f+x*.4f;return behind;};
    const auto body=blend(ContrastInk::body,{5/255.f,12/255.f,27/255.f});
    const auto ink=blend(ContrastInk::ink,body);
    CHECK((luma(ink)+.05f)/(luma(body)+.05f)>4.5f);
}

int main() {
    high_contrast_skin();
    {
        android_haptic::Limiter gate;
        CHECK(!gate.allow(false,0) && gate.allow(true,0));
        CHECK(!gate.allow(true,20) && !gate.allow(false,50) && gate.allow(true,50));
        CHECK(!gate.allow(true,99) && gate.allow(true,100));
        CHECK(!android_haptic::available());
        auto layout=make_layout(1080,2340,{0,0,1080,2340},400,320,Arrangement::Auto,true);
        Pad p;
        auto a=find(layout,Control::A);
        CHECK(p.down(layout,{1,1},a.x,a.y));
        CHECK(!p.down(layout,{1,1},a.x,a.y)); // repeated event cannot buzz
        const auto r=layout.screens.rect[1];
        CHECK(!p.down(layout,{1,2},r.x+r.w/2,r.y+r.h/2)); // actual stylus, not virtual control
        CHECK(p.sample(layout).touching);
    }

    {
        NoticeHit hit;
        hit.update({100,20,180,60},.2f);
        CHECK(!hit.hit(150,40));
        hit.update({100,20,180,60},1.f);
        CHECK(hit.hit(150,40) && !hit.hit(99,40) && !hit.hit(280,40));
        hit.clear();
        CHECK(!hit.hit(150,40));
    }

    left_handed_controls();
    skin_art();
    page_finger();
    size_and_visibility();
    geometry(); simultaneous_inputs(); tap_actions();
    std::puts("phone layout, safe areas, orientation, multi-touch and actions OK");
}
