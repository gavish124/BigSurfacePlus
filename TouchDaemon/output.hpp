// SPDX-License-Identifier: GPL-2.0-or-later
//
// Turns the fingers found in each frame into what BigSurface's touch screen driver expects.
//
// macOS treats one finger as a pointer that clicks, and two or more as a trackpad gesture. So:
//  - A new single finger is held back briefly. If a second one follows, nothing was clicked.
//  - When a gesture ends with one finger still down, that finger is ignored until it lifts,
//    or it would click or drag wherever it is.
//  - A drag that is already going ignores further fingers.
#pragma once

#include "SurfaceTouchHostControllerShared.h"

#include <cmath>
#include <cstdint>
#include <functional>
#include <map>

namespace touchd {

struct Finger {
    double x, y;        // 0-1
};

class Output {
public:
    using Fingers = std::map<int, Finger>;
    enum class State { Idle, Pending, Single, Multi, Drain };

    // send: one frame to the driver. pause: wait this many milliseconds.
    Output(double width_cm, double height_cm, std::function<void(const THCContacts &)> send, std::function<void(int)> pause)
        : m_width(width_cm), m_height(height_cm), m_send(std::move(send)), m_pause(std::move(pause)) {}

    State state() const { return m_state; }
    bool active() const { return m_state != State::Idle; }

    void update(const Fingers &now, double ms) {
        switch (m_state) {
        case State::Idle:
        case State::Drain:
            if (now.empty())
                m_state = State::Idle;
            else if (now.size() >= 2)
                multi(now);
            else if (m_state == State::Idle)
                begin(now, ms);
            break;

        case State::Pending:
            if (now.size() >= 2) {
                multi(now);
            } else if (now.empty() || now.begin()->first != m_id) {
                tap();
                m_state = State::Idle;
                if (!now.empty())
                    begin(now, ms);
            } else {
                m_last = now.begin()->second;
                if (ms - m_start_ms >= HOLD_MS || distance(m_start, m_last) >= HOLD_CM) {
                    m_state = State::Single;
                    single(m_start, true);
                    single(m_last, true);
                }
            }
            break;

        case State::Single: {
            auto it = now.find(m_id);
            if (it != now.end())
                m_far = m_far || distance(m_start, it->second) >= DRAG_CM;
            const bool dragging = m_far && ms - m_start_ms >= DRAG_MS;
            if (it != now.end() && (now.size() == 1 || dragging)) {
                m_last = it->second;
                single(m_last, true);
            } else {
                single(m_last, false);
                if (now.size() >= 2)
                    multi(now);
                else
                    m_state = now.empty() ? State::Idle : State::Drain;
            }
            break;
        }

        case State::Multi:
            if (now.size() >= 2) {
                multi(now);
            } else {
                gesture({});
                m_state = now.empty() ? State::Idle : State::Drain;
            }
            break;
        }
    }

private:
    static constexpr double HOLD_MS = 35;       // wait this long for a second finger
    static constexpr double HOLD_CM = 0.4;      // or until the first one moved this far
    static constexpr double DRAG_MS = 250;
    static constexpr double DRAG_CM = 1.0;
    static constexpr int TAP_STEP_MS = 10;

    double m_width, m_height;
    std::function<void(const THCContacts &)> m_send;
    std::function<void(int)> m_pause;
    State m_state = State::Idle;
    int m_id = 0;
    Finger m_start {}, m_last {};
    double m_start_ms = 0;
    bool m_far = false;
    Fingers m_sent;             // fingers of the running gesture

    double distance(const Finger &a, const Finger &b) const {
        return std::hypot((a.x - b.x) * m_width, (a.y - b.y) * m_height);
    }

    static THCContact contact(int id, const Finger &f, bool touching) {
        auto scale = [](double v) { return (UInt16)std::lround(std::fmin(std::fmax(v, 0), 1) * kTHCMaxPosition); };
        THCContact c;
        c.touching = touching;
        c.contact_id = (UInt8)(id & 0x7f);
        c.x = scale(f.x);
        c.y = scale(f.y);
        return c;
    }

    void begin(const Fingers &now, double ms) {
        m_state = State::Pending;
        m_id = now.begin()->first;
        m_start = m_last = now.begin()->second;
        m_start_ms = ms;
        m_far = false;
    }

    void single(const Finger &f, bool touching) {
        THCContacts c {};
        c.count = 1;
        c.contacts[0] = contact(m_id, f, touching);
        m_send(c);
    }

    // A tap that ended while it was held back. The driver only moves the pointer on the first
    // report and presses on the second.
    void tap() {
        single(m_start, true);
        m_pause(TAP_STEP_MS);
        single(m_start, true);
        m_pause(TAP_STEP_MS);
        single(m_start, false);
    }

    void multi(const Fingers &now) {
        m_state = State::Multi;
        gesture(now);
    }

    void gesture(const Fingers &now) {
        THCContacts c {};
        for (const auto &f : now)
            if (c.count < kTHCMaxContacts)
                c.contacts[c.count++] = contact(f.first, f.second, true);
        for (const auto &f : m_sent)
            if (!now.count(f.first) && c.count < kTHCMaxContacts)
                c.contacts[c.count++] = contact(f.first, f.second, false);
        m_sent = now;
        if (c.count)
            m_send(c);
    }
};

} // namespace touchd
