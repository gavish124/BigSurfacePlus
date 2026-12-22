// SPDX-License-Identifier: GPL-2.0-or-later
//
// Turns the pen states calculated by iptsd into clean pen events for BigSurface's driver.
//
//  - The signal can drop out for up to about 90 ms in the middle of a stroke. The stroke goes on.
//  - The side button flickers while the tip is pressed hard, so what counts is its state when the
//    stroke begins.
//  - A stroke only ends when two samples in a row say so.
#pragma once

#include "SurfaceTouchHostControllerShared.h"

#include <cmath>
#include <cstdint>
#include <functional>

namespace touchd {

struct PenSample {
    bool in_range, touching, button, eraser;
    double x, y;                // 0-1
    double pressure;            // 0-1
    double altitude, azimuth;   // radians, altitude 0 = upright
};

class Pen {
public:
    explicit Pen(std::function<void(const THCPen &)> send) : m_send(std::move(send)) {}

    bool active() const { return m_in_range; }

    // Fingers are ignored while the pen is near the screen and shortly after: that is the hand.
    bool blocks_fingers(double ms) const { return m_in_range || ms - m_left_ms < AFTER_PEN_MS; }

    void update(const PenSample &s, double ms) {
        if (!s.in_range) {
            if (m_in_range && ms - m_seen_ms >= (m_touching ? DROPOUT_MS : LEAVE_MS))
                leave(ms);
            return;
        }
        m_seen_ms = ms;
        if (s.button != m_button_raw) {
            m_button_raw = s.button;
            m_button_ms = ms;
        }
        if (ms - m_button_ms >= BUTTON_MS)
            m_button = m_button_raw;

        if (s.touching) {
            if (!m_touching) {
                m_touching = true;
                m_stroke_button = m_button && !s.eraser;
                m_stroke_eraser = s.eraser;
                if (!m_in_range)
                    send(s, false);     // macOS wants to see the pointer arrive before it presses
            }
            m_misses = 0;
            m_pressure = s.pressure;
        } else if (m_touching && ++m_misses >= 2) {
            m_touching = false;
        }
        m_in_range = true;
        send(s, m_touching);
    }

    // Call now and then: the device may stop sending without a last "out of range".
    void tick(double ms) {
        if (m_in_range && ms - m_seen_ms >= DROPOUT_MS)
            leave(ms);
    }

private:
    static constexpr double DROPOUT_MS = 110;
    static constexpr double LEAVE_MS = 30;
    static constexpr double BUTTON_MS = 40;
    static constexpr double AFTER_PEN_MS = 300;

    std::function<void(const THCPen &)> m_send;
    THCPen m_last {};
    bool m_in_range = false, m_touching = false;
    bool m_button_raw = false, m_button = false;
    bool m_stroke_button = false, m_stroke_eraser = false;
    int m_misses = 0;
    double m_pressure = 0, m_seen_ms = 0, m_button_ms = 0, m_left_ms = -1e9;

    void send(const PenSample &s, bool touching) {
        auto scale = [](double v, double max) { return std::lround(std::fmin(std::fmax(v, 0), 1) * max); };
        THCPen p {};
        p.in_range = 1;
        p.touching = touching;
        p.button = touching && m_stroke_button;
        p.eraser = touching && m_stroke_eraser;
        p.x = (UInt16)scale(s.x, kTHCMaxPosition);
        p.y = (UInt16)scale(s.y, kTHCMaxPosition);
        p.pressure = touching ? (UInt16)scale(m_pressure, kTHCMaxPressure) : 0;
        const double t = std::tan(std::fmin(s.altitude, 1.5));
        p.tilt_x = (SInt16)std::lround(std::atan(t * std::cos(s.azimuth)) * 18000 / M_PI);
        p.tilt_y = (SInt16)std::lround(-std::atan(t * std::sin(s.azimuth)) * 18000 / M_PI);
        m_last = p;
        m_send(p);
    }

    void leave(double ms) {
        // First lift the tip, then leave: the driver sends nothing for a pen that is out of range.
        m_last.touching = m_last.button = m_last.eraser = 0;
        m_last.pressure = 0;
        m_send(m_last);
        m_last.in_range = 0;
        m_send(m_last);
        m_in_range = m_touching = m_button = m_button_raw = false;
        m_misses = 0;
        m_left_ms = ms;
    }
};

} // namespace touchd
