// SPDX-License-Identifier: GPL-2.0-or-later
//
// surface-touchd: multi-touch for the Surface Pro 9 touchscreen on macOS.
//
// Gets the raw sensor data from BigSurface.kext, finds the fingers with the contact detection of
// linux-surface/iptsd, and sends them back to the kext. Has to run as root.
//
//   surface-touchd                      run until terminated
//   surface-touchd --replay <file> [-v] process a recording made with touchrec, no hardware used

// MacTypes.h has a Point too, and iptsd wants that name.
#define Point MacPoint
#include "output.hpp"
#include "pen.hpp"
#include <IOKit/IODataQueueClient.h>
#include <IOKit/IOKitLib.h>
#include <mach/mach.h>
#include <pthread/qos.h>
#undef Point

#include <contacts/finder.hpp>
#include <core/generic/config.hpp>
#include <core/generic/dft.hpp>
#include <ipts/parser.hpp>

#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <optional>
#include <set>
#include <unistd.h>
#include <vector>

namespace ipts = iptsd::ipts;
namespace contacts = iptsd::contacts;

#define METADATA_REPORT 6

static volatile sig_atomic_t stop_now;

static double now_ms() {
    using namespace std::chrono;
    return duration<double, std::milli>(steady_clock::now().time_since_epoch()).count();
}

static contacts::Config<f64> make_config(double width, double height) {
    // iptsd's defaults, except for the thresholds (40 and 36 there). On the Pro 9 a moving finger
    // only reaches about 48 of 255, and dropped out for single frames. Sizes in cm.
    contacts::Config<f64> c {};
    const f64 diagonal = std::hypot(width, height);
    c.detection.normalize = true;
    c.detection.activation_threshold = 20 / 255.0;
    c.detection.deactivation_threshold = 16 / 255.0;
    c.detection.neutral_value_algorithm = contacts::detection::neutral::Algorithm::MODE;
    c.detection.neutral_value_backoff = 16;
    c.validation.track_validity = true;
    c.validation.size_limits = Vector2<f64> {0.2 / diagonal, 2.0 / diagonal};
    c.validation.aspect_limits = Vector2<f64> {1.0, 2.5};
    c.stability.size_threshold = Vector2<f64> {0.1 / diagonal, 0.5 / diagonal};
    c.stability.position_threshold = Vector2<f64> {0.04 / diagonal, 2.0 / diagonal};
    c.stability.orientation_threshold = Vector2<f64> {1.0 / 180, 15.0 / 180};
    return c;
}

static iptsd::core::DftStylus make_stylus(const ipts::Metadata &meta) {
    iptsd::core::Config c {};
    c.width = meta.width;
    c.height = meta.height;
    c.invert_x = meta.invert_x;
    c.invert_y = meta.invert_y;
    iptsd::core::DeviceInfo info {};
    info.meta = meta;
    return {c, info};
}

class Processor {
public:
    Processor(const ipts::Metadata &meta, touchd::Output &output, touchd::Pen &pen)
        : m_meta(meta), m_output(output), m_pen(pen), m_stylus(make_stylus(meta)), m_finder(make_config(meta.width, meta.height)) {
        m_parser.on_dft = [this](const ipts::samples::DftWindow &w) {
            if (!m_stylus.input(w))
                return;                 // only part of a new state
            const ipts::samples::Stylus &s = m_stylus.get_stylus();
            m_pen.update({s.proximity, s.contact, s.button, s.rubber, s.x, s.y, s.pressure, s.altitude, s.azimuth}, m_ms);
        };
        m_parser.on_touch = [this](const ipts::samples::Touch &t) { touch(t); };
    }

    void process(uint8_t *data, size_t size, double ms) {
        m_ms = ms;
        m_parser.parse(gsl::span<u8> {data, size});
    }

    // No data for a while although fingers were down
    void timeout(double ms) {
        m_finder.reset();
        m_positions.clear();
        m_output.update({}, ms);
    }

    size_t frames = 0, found = 0;       // for --replay
    bool debug = false;

private:
    static constexpr double OVERSHOOT_CM = 0.5;

    ipts::Metadata m_meta;
    touchd::Output &m_output;
    touchd::Pen &m_pen;
    iptsd::core::DftStylus m_stylus;
    ipts::Parser m_parser {};
    contacts::Finder<f64> m_finder;
    Image<f64> m_heatmap {};
    std::vector<contacts::Contact<f64>> m_contacts {};
    touchd::Output::Fingers m_positions;
    double m_ms = 0;

    void touch(const ipts::samples::Touch &data) {
        const Eigen::Index rows = data.rows, cols = data.columns;
        if (!rows || !cols || data.max <= data.min)
            return;
        const Eigen::Map<const Image<u8>> mapped {data.heatmap.data(), rows, cols};
        const f64 min = data.min, max = data.max;
        m_heatmap = 1.0 - (mapped.cast<f64>() - min) / (max - min);    // a touch lowers the value
        m_finder.find(m_heatmap, m_contacts);
        if (debug)
            for (const auto &c : m_contacts)
                printf("    %.0f idx %d valid %d stable %d pos %.2f %.2f size %.2f %.2f aspect %.2f amp %.2f\n", m_ms, c.index ? (int)*c.index : -1, c.valid.value_or(true), c.stable.value_or(true),
                       c.mean.x() * m_meta.width, c.mean.y() * m_meta.height, c.size.x() * std::hypot(m_meta.width, m_meta.height), c.size.y() * std::hypot(m_meta.width, m_meta.height), c.size.maxCoeff() / c.size.minCoeff(), c.amplitude);

        touchd::Output::Fingers fingers;
        const f64 ox = OVERSHOOT_CM / m_meta.width, oy = OVERSHOOT_CM / m_meta.height;
        for (const auto &c : m_contacts) {
            if (!c.index.has_value() || !c.valid.value_or(true))
                continue;               // palms and other shapes that are not fingers
            const int id = (int)c.index.value();
            touchd::Finger f {c.mean.x(), c.mean.y()};
            if (m_meta.invert_x) f.x = 1 - f.x;
            if (m_meta.invert_y) f.y = 1 - f.y;
            if (f.x < -ox || f.x > 1 + ox || f.y < -oy || f.y > 1 + oy)
                continue;
            auto old = m_positions.find(id);
            if (!c.stable.value_or(true) && old != m_positions.end())
                f = old->second;        // ignore jitter
            fingers[id] = f;
        }
        m_positions = fingers;
        frames++;
        found = fingers.size();
        if (m_pen.blocks_fingers(m_ms))
            fingers.clear();
        m_output.update(fingers, m_ms);
    }
};

static std::optional<ipts::Metadata> parse_metadata(std::vector<uint8_t> data) {
    std::optional<ipts::Metadata> meta;
    try {
        ipts::Parser p {};
        p.on_metadata = [&](const ipts::Metadata &m) { meta = m; };
        p.parse<u8>(gsl::span<u8> {data.data(), data.size()});
    } catch (const std::exception &e) {
        fprintf(stderr, "metadata: %s\n", e.what());
    }
    if (meta && (meta->width <= 0 || meta->height <= 0))
        meta.reset();
    return meta;
}

static int replay(const char *path, bool verbose, bool debug) {
    std::ifstream in(path, std::ios::binary);
    std::vector<char> all((std::istreambuf_iterator<char>(in)), {});
    size_t pos = 0;
    auto next = [&](uint32_t &ms, std::vector<uint8_t> &data) {
        uint32_t head[2];
        if (pos + 8 > all.size()) return false;
        memcpy(head, &all[pos], 8);
        if (pos + 8 + head[1] > all.size()) return false;
        ms = head[0];
        data.assign(all.begin() + pos + 8, all.begin() + pos + 8 + head[1]);
        pos += 8 + head[1];
        return true;
    };
    uint32_t ms;
    std::vector<uint8_t> data;
    if (!next(ms, data)) { fprintf(stderr, "cannot read %s\n", path); return 1; }
    auto meta = parse_metadata(data);
    if (!meta) { fprintf(stderr, "no metadata\n"); return 1; }
    printf("screen %.2f x %.2f cm, %d x %d, invert %d %d\n", meta->width, meta->height, meta->columns, meta->rows, meta->invert_x, meta->invert_y);

    double t = 0;
    std::set<int> down;
    size_t sent = 0;
    touchd::Output out(meta->width, meta->height, [&](const THCContacts &c) {
        sent++;
        for (int i = 0; i < c.count; i++) {
            const THCContact &k = c.contacts[i];
            const bool was = down.count(k.contact_id);
            if (k.touching) down.insert(k.contact_id); else down.erase(k.contact_id);
            if (verbose && was != (bool)k.touching)
                printf("%6.0f ms  %s finger %d at %5.2f %5.2f cm (%s, %zu down)\n", t, k.touching ? "down" : "up  ", k.contact_id,
                       k.x * meta->width / kTHCMaxPosition, k.y * meta->height / kTHCMaxPosition, c.count == 1 ? "pointer" : "gesture", down.size());
        }
    }, [](int) {});
    THCPen before {};
    size_t pen_sent = 0, strokes = 0;
    double stroke_start = 0;
    touchd::Pen pen([&](const THCPen &p) {
        pen_sent++;
        const bool down = p.touching, was = before.touching;
        if (down && !was) { strokes++; stroke_start = t; }
        if (verbose && (down != was || p.in_range != before.in_range))
            printf("%6.0f ms  pen %s%s%s at %5.2f %5.2f cm, pressure %.2f\n", t, !p.in_range ? "leaves" : down ? "down" : was ? "up" : "hovers",
                   p.button ? " +button" : "", p.eraser ? " +eraser" : "", p.x * meta->width / kTHCMaxPosition, p.y * meta->height / kTHCMaxPosition, (double)p.pressure / kTHCMaxPressure);
        before = p;
    });
    Processor proc(*meta, out, pen);
    proc.debug = debug;
    size_t last = 0, errors = 0;
    double cost = 0, worst = 0;
    while (next(ms, data)) {
        if (data.size() < 3) continue;
        t = ms;
        const double a = now_ms();
        pen.tick(ms);
        try { proc.process(data.data(), data.size(), ms); } catch (const std::exception &e) { if (!errors++) printf("error: %s\n", e.what()); }
        const double b = now_ms() - a;
        cost += b;
        worst = std::max(worst, b);
        if (proc.found != last) { printf("%6u ms  %zu fingers\n", ms, proc.found); last = proc.found; }
    }
    if (pen_sent) printf("pen: %zu sent, %zu strokes, %s at the end\n", pen_sent, strokes, before.in_range ? "still in range" : "gone");
    printf("%zu frames, %zu sent, %zu errors, still down %zu, %.3f ms per frame, worst %.2f ms\n", proc.frames, sent, errors, down.size(), cost / std::max<size_t>(1, proc.frames), worst);
    return 0;
}

// One connection to the driver. Returns when it is lost or the program should stop.
static void run_once() {
    io_service_t svc = IOServiceGetMatchingService(0, IOServiceMatching(kTHCServiceClass));
    if (!svc) return;
    io_connect_t con = 0;
    kern_return_t r = IOServiceOpen(svc, mach_task_self(), 0, &con);
    IOObjectRelease(svc);
    if (r) return;
    struct Close { io_connect_t c; ~Close() { IOServiceClose(c); } } closer {con};    // also ends multi-touch

    THCInfo info {};
    size_t size = sizeof(info);
    if (IOConnectCallStructMethod(con, kTHCMethodGetInfo, nullptr, 0, &info, &size) || info.interface_version != kTHCInterfaceVersion)
        return;
    std::vector<uint8_t> raw(kTHCMaxFeatureSize);
    uint64_t id = METADATA_REPORT;
    size = raw.size();
    if (IOConnectCallMethod(con, kTHCMethodGetFeature, &id, 1, nullptr, 0, nullptr, nullptr, raw.data(), &size))
        return;
    raw.resize(size);
    auto meta = parse_metadata(raw);
    if (!meta) return;

    mach_vm_address_t addr = 0;
    mach_vm_size_t mapped = 0;
    if (IOConnectMapMemory64(con, kTHCQueueMemoryType, mach_task_self(), &addr, &mapped, kIOMapAnywhere))
        return;
    auto *queue = reinterpret_cast<IODataQueueMemory *>(addr);
    mach_port_t port = IODataQueueAllocateNotificationPort();
    struct Port { mach_port_t p; ~Port() { mach_port_mod_refs(mach_task_self(), p, MACH_PORT_RIGHT_RECEIVE, -1); } } port_closer {port};
    if (IOConnectSetNotificationPort(con, kTHCQueueMemoryType, port, 0))
        return;

    bool lost = false;
    touchd::Output out(meta->width, meta->height, [&](const THCContacts &c) {
        const kern_return_t e = IOConnectCallStructMethod(con, kTHCMethodSendContacts, &c, sizeof(c), nullptr, nullptr);
        if (e == MACH_SEND_INVALID_DEST || e == kIOReturnNotAttached)
            lost = true;
    }, [](int ms) { usleep(ms * 1000); });
    bool pen_supported = true;
    touchd::Pen pen([&](const THCPen &p) {
        if (!pen_supported)
            return;
        const kern_return_t e = IOConnectCallStructMethod(con, kTHCMethodSendPen, &p, sizeof(p), nullptr, nullptr);
        if (e == kIOReturnUnsupported) {
            pen_supported = false;
            fprintf(stderr, "surface-touchd: this BigSurface.kext has no pen support, update it\n");
        }
    });
    Processor proc(*meta, out, pen);

    uint64_t on = 1;
    if (IOConnectCallScalarMethod(con, kTHCMethodSetMultitouch, &on, 1, nullptr, nullptr))
        return;
    fprintf(stderr, "surface-touchd: running, %04x:%04x, %.1f x %.1f cm\n", info.vendor, info.product, meta->width, meta->height);

    std::vector<uint8_t> buf(info.max_report_size);
    double last_data = now_ms();
    int errors = 0;
    while (!stop_now && !lost) {
        while (IODataQueueDataAvailable(queue)) {
            uint32_t n = (uint32_t)buf.size();
            if (IODataQueueDequeue(queue, buf.data(), &n) != kIOReturnSuccess)
                break;
            if (n < 3 || buf[0] < 0x07 || buf[0] > 0x1c)
                continue;               // not raw touch data
            last_data = now_ms();
            try {
                proc.process(buf.data(), n, last_data);
                errors = 0;
            } catch (const std::exception &e) {
                if (errors++ == 0) fprintf(stderr, "surface-touchd: %s\n", e.what());
            }
        }
        pen.tick(now_ms());
        if (out.active() && now_ms() - last_data > 200)
            proc.timeout(now_ms());
        struct { mach_msg_header_t head; uint8_t body[256]; } msg;
        mach_msg(&msg.head, MACH_RCV_MSG | MACH_RCV_TIMEOUT, 0, sizeof(msg), port, out.active() || pen.active() ? 50 : 1000, MACH_PORT_NULL);
    }
}

int main(int argc, char **argv) {
    if (argc >= 3 && !strcmp(argv[1], "--replay"))
        return replay(argv[2], argc > 3, argc > 3 && !strcmp(argv[3], "-d"));
    if (argc != 1) { fprintf(stderr, "usage: surface-touchd [--replay <file> [-v]]\n"); return 2; }
    if (geteuid() != 0) { fprintf(stderr, "surface-touchd has to run as root.\n"); return 2; }
    pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
    signal(SIGINT, [](int) { stop_now = 1; });
    signal(SIGTERM, [](int) { stop_now = 1; });
    while (!stop_now) {
        run_once();
        for (int i = 0; i < 20 && !stop_now; i++)
            usleep(100000);             // the touchscreen starts a few seconds after the kext
    }
    return 0;
}
