#include <cmath>
#include <cstdio>

#include "presentation/interaction/smooth_scroll.h"

namespace {

using mediapeek::SmoothScroll;

int failures = 0;

void Check(bool condition, const char* name) {
    if (!condition) {
        std::printf("FAIL: %s\n", name);
        ++failures;
    }
}

bool Near(float actual, float expected, float epsilon) {
    return std::abs(actual - expected) <= epsilon;
}

}  // namespace

int RunSmoothScrollTests() {
    // 落位、停止与复位保持位置与目标一致。
    {
        SmoothScroll scroll;
        scroll.SnapTo(120.0f);
        Check(Near(scroll.position(), 120.0f, 0.001f) &&
                  Near(scroll.target(), 120.0f, 0.001f) && !scroll.moving(),
              "smooth scroll snap to position");
        Check(!scroll.Advance(1.0 / 60.0), "smooth scroll idle advance");
        scroll.Reset();
        Check(Near(scroll.position(), 0.0f, 0.001f) && !scroll.moving(),
              "smooth scroll reset");
        scroll.SetTarget(-24.0f);
        Check(scroll.moving(), "smooth scroll starts moving on target");
        scroll.Advance(0.05);
        const float held = scroll.position();
        scroll.Stop();
        Check(!scroll.moving() && Near(scroll.position(), held, 0.001f) &&
                  Near(scroll.target(), held, 0.001f),
              "smooth scroll stop holds position");
    }
    // 单格滚动：单调逼近、无过冲、有限帧数内落位。
    {
        SmoothScroll scroll;
        scroll.SetTarget(-24.0f);
        float previous = 0.0f;
        bool monotonic = true;
        bool bounded = true;
        int frames = 0;
        for (; frames < 240 && scroll.moving(); ++frames) {
            scroll.Advance(1.0 / 60.0);
            if (scroll.position() > previous + 0.0001f) {
                monotonic = false;
            }
            if (scroll.position() < -24.0001f) {
                bounded = false;
            }
            previous = scroll.position();
        }
        Check(monotonic, "smooth scroll monotonic approach");
        Check(bounded, "smooth scroll no overshoot");
        Check(!scroll.moving() && Near(scroll.position(), -24.0f, 0.001f),
              "smooth scroll settles on target");
        Check(frames >= 6 && frames <= 30, "smooth scroll settles within frame budget");
    }
    // 帧率无关：同一时长 60Hz 与 120Hz 推进结果一致。
    {
        SmoothScroll sixty;
        SmoothScroll oneTwenty;
        sixty.SetTarget(96.0f);
        oneTwenty.SetTarget(96.0f);
        for (int i = 0; i < 12; ++i) {
            sixty.Advance(1.0 / 60.0);
        }
        for (int i = 0; i < 24; ++i) {
            oneTwenty.Advance(1.0 / 120.0);
        }
        Check(Near(sixty.position(), oneTwenty.position(), 0.01f),
              "smooth scroll frame-rate independent");
    }
    // 连续输入：改目标不重置位置，速度连续累积并收敛到最终目标。
    {
        SmoothScroll scroll;
        scroll.SetTarget(48.0f);
        for (int i = 0; i < 3; ++i) {
            scroll.Advance(1.0 / 60.0);
        }
        const float before = scroll.position();
        scroll.SetTarget(120.0f);
        Check(Near(scroll.position(), before, 0.001f) && scroll.moving(),
              "smooth scroll retarget keeps position");
        // 同方向续接时保留已有速度：下一帧位移应大于从静止重新起步的对照实例。
        SmoothScroll fresh;
        fresh.SnapTo(before);
        fresh.SetTarget(120.0f);
        fresh.Advance(1.0 / 60.0);
        scroll.Advance(1.0 / 60.0);
        Check(scroll.position() > fresh.position() + 0.001f,
              "smooth scroll retarget keeps momentum");
        for (int i = 0; i < 240 && scroll.moving(); ++i) {
            scroll.Advance(1.0 / 60.0);
        }
        Check(!scroll.moving() && Near(scroll.position(), 120.0f, 0.001f),
              "smooth scroll converges after retarget");
    }
    // 长时间停顿后恢复：单步推进受上限约束且不产生非有限值。
    {
        SmoothScroll scroll;
        scroll.SetTarget(24.0f);
        scroll.Advance(10.0);
        Check(std::isfinite(scroll.position()) && scroll.position() > 0.0f &&
                  scroll.position() <= 24.001f,
              "smooth scroll large delta bounded");
        for (int i = 0; i < 120 && scroll.moving(); ++i) {
            scroll.Advance(1.0 / 60.0);
        }
        Check(!scroll.moving() && Near(scroll.position(), 24.0f, 0.001f),
              "smooth scroll settles after large delta");
    }
    // 微小位移直接落位，避免长尾帧。
    {
        SmoothScroll scroll;
        scroll.SnapTo(10.0f);
        scroll.SetTarget(10.1f);
        Check(!scroll.moving() && Near(scroll.position(), 10.1f, 0.001f),
              "smooth scroll micro distance snaps");
    }
    return failures;
}
