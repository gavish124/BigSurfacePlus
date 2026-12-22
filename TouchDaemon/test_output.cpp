// SPDX-License-Identifier: GPL-2.0-or-later
// Checks the rules in output.hpp and pen.hpp with made-up fingers and pens.
#include "output.hpp"
#include "pen.hpp"
#include <cstdio>
#include <string>
using namespace touchd;
static int failed;
static void check(const char *name, const std::string &got, const std::string &want) {
    printf("%s %s: %s\n", got == want ? "ok  " : "FAIL", name, got.c_str());
    if (got != want) { printf("     wanted %s\n", want.c_str()); failed++; }
}
struct Run {
    std::string log; std::string last;
    Output o {27.4, 18.3, [this](const THCContacts &c) {
        std::string s = c.count == 1 ? "P" : "G";
        for (int i = 0; i < c.count; i++) s += std::string(c.contacts[i].touching ? "+" : "-") + std::to_string(c.contacts[i].contact_id);
        if (s != last || c.count == 1) { if (s != last) log += s + " "; last = s; }
    }, [](int) {}};
    double t = 0;
    void f(Output::Fingers n, int frames = 1) { for (int i = 0; i < frames; i++) { o.update(n, t); t += 10; } }
};
struct PenRun {
    std::string log, last;
    Pen pen {[this](const THCPen &p) {
        std::string s = !p.in_range ? "away" : p.touching ? "down" : "hover";
        if (p.button) s += "+button";
        if (p.eraser) s += "+eraser";
        if (s != last) log += s + " ";
        last = s;
    }};
    double t = 0;
    void f(PenSample s, int n = 1) { for (int i = 0; i < n; i++) { pen.update(s, t); t += 13; } }
};
int main() {
    const PenSample gone {}, hover {true}, tip {true, true, false, false, .5, .5, .4}, button {true, false, true}, tip_button {true, true, true, false, .5, .5, .4}, eraser {true, true, false, true, .5, .5, .4};
    { PenRun r; r.f(hover, 5); r.f(tip, 20); r.f(hover, 5); r.f(gone, 5); check("pen stroke", r.log, "hover down hover away "); }
    { PenRun r; r.f(tip, 9); r.f(gone, 6); r.f(tip, 9); check("pen dropout within a stroke", r.log, "hover down "); }
    { PenRun r; r.f(tip, 9); r.f(gone, 12); check("pen taken away without a lift", r.log, "hover down hover away "); }
    { PenRun r; r.f(tip, 9); r.f(hover, 1); r.f(tip, 9); check("one sample without contact", r.log, "hover down "); }
    { PenRun r; r.f(tip, 9); r.f(tip_button, 9); r.f(tip, 9); check("side button flickers within a stroke", r.log, "hover down "); }
    { PenRun r; r.f(button, 9); r.f(tip_button, 9); r.f(hover, 3); check("side button held before the stroke", r.log, "hover down+button hover "); }
    { PenRun r; r.f(eraser, 9); r.f(gone, 12); check("eraser", r.log, "hover down+eraser hover away "); }
    { PenRun r; r.f(tip, 9); r.t += 200; r.pen.tick(r.t); check("data stops", r.log, "hover down hover away "); }
    { PenRun r; r.f(tip, 3); bool a = r.pen.blocks_fingers(r.t); r.f(gone, 12); bool b = r.pen.blocks_fingers(r.t), c = r.pen.blocks_fingers(r.t + 400); check("hand is ignored while the pen is near", std::string() + "NY"[a] + "NY"[b] + "NY"[c], "YYN"); }
    { Run r; r.f({{0,{.5,.5}}}, 2); r.f({}); check("quick tap clicks", r.log, "P+0 P-0 "); }
    { Run r; r.f({{0,{.5,.5}}}, 50); r.f({}); check("long press", r.log, "P+0 P-0 "); }
    { Run r; r.f({{0,{.5,.5}}}, 2); r.f({{0,{.5,.5}},{1,{.6,.5}}}, 9); r.f({}); check("second finger just after the first: no click", r.log, "G+0+1 G-0-1 "); }
    { Run r; r.f({{0,{.5,.5}},{1,{.6,.5}}}, 9); r.f({{1,{.6,.5}}}, 30); r.f({}); r.f({{0,{.2,.2}}}, 9); r.f({}); check("finger left over after a gesture is ignored", r.log, "G+0+1 G-0-1 P+0 P-0 "); }
    { Run r; for (int i = 0; i < 60; i++) r.f({{0,{.1+i*.01,.5}}}); r.f({{0,{.7,.5}},{1,{.9,.9}}}, 9); r.f({{0,{.8,.5}}}, 3); r.f({}); check("drag ignores a second finger", r.log, "P+0 P-0 "); }
    { Run r; r.f({{0,{.5,.5}}}, 10); r.f({{0,{.5,.5}},{1,{.6,.5}}}, 9); r.f({}); check("resting finger, then a second one", r.log, "P+0 P-0 G+0+1 G-0-1 "); }
    { Run r; r.f({{0,{.5,.5}},{1,{.6,.5}},{2,{.7,.5}}}, 5); r.f({{0,{.5,.5}},{2,{.7,.5}}}, 5); r.f({}); check("three to two fingers", r.log, "G+0+1+2 G+0+2-1 G+0+2 G-0-2 "); }
    { Run r; Output::Fingers n; for (int i = 0; i < 12; i++) n[i] = {.05*i,.5}; r.f(n, 3); r.f({}); check("more than 10 fingers", r.log, "G+0+1+2+3+4+5+6+7+8+9 G-0-1-2-3-4-5-6-7-8-9 "); }
    printf(failed ? "%d FAILED\n" : "all passed\n", failed); return failed;
}
