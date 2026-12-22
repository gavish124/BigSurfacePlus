// SPDX-License-Identifier: GPL-2.0-or-later
// touchrec <seconds> <file>: switches the touchscreen to raw multi-touch data and records it.
// File format, repeated: u32 milliseconds, u32 size, report bytes. The first record is the
// metadata feature report. Has to run as root. The screen goes back to one finger at the end.
#include <IOKit/IOKitLib.h>
#include <IOKit/IODataQueueClient.h>
#include <mach/mach.h>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>
#include "SurfaceTouchHostControllerShared.h"

static volatile sig_atomic_t stop_now;
static void on_signal(int) { stop_now = 1; }

int main(int argc, char **argv) {
    int seconds = argc == 3 ? atoi(argv[1]) : 0;
    if (seconds < 1 || seconds > 120) { fprintf(stderr, "usage: touchrec <seconds 1-120> <file>\n"); return 2; }
    if (geteuid() != 0) { fprintf(stderr, "Run this with sudo.\n"); return 2; }

    io_service_t svc = IOServiceGetMatchingService(0, IOServiceMatching(kTHCServiceClass));
    if (!svc) { fprintf(stderr, "touch driver not loaded\n"); return 1; }
    io_connect_t con = 0;
    kern_return_t r = IOServiceOpen(svc, mach_task_self(), 0, &con);
    IOObjectRelease(svc);
    if (r) { fprintf(stderr, "could not connect: 0x%08x\n", r); return 1; }

    THCInfo info = {};
    size_t size = sizeof(info);
    r = IOConnectCallStructMethod(con, kTHCMethodGetInfo, nullptr, 0, &info, &size);
    if (r) { fprintf(stderr, "touchscreen not ready: 0x%08x\n", r); return 1; }
    printf("device %04x:%04x, interface %u, largest report %u\n", info.vendor, info.product, info.interface_version, info.max_report_size);

    FILE *f = fopen(argv[2], "wb");
    if (!f) { perror(argv[2]); return 1; }
    auto start = std::chrono::steady_clock::now();
    auto put = [&](const void *data, uint32_t n) {
        uint32_t ms = (uint32_t)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
        fwrite(&ms, 4, 1, f); fwrite(&n, 4, 1, f); fwrite(data, 1, n, f);
    };

    uint8_t meta[kTHCMaxFeatureSize];
    uint64_t id = 6;
    size = sizeof(meta);
    r = IOConnectCallMethod(con, kTHCMethodGetFeature, &id, 1, nullptr, 0, nullptr, nullptr, meta, &size);
    printf("metadata: 0x%08x, %zu bytes\n", r, r ? 0 : size);
    put(meta, r ? 0 : (uint32_t)size);

    mach_vm_address_t addr = 0;
    mach_vm_size_t mapped = 0;
    r = IOConnectMapMemory64(con, kTHCQueueMemoryType, mach_task_self(), &addr, &mapped, kIOMapAnywhere);
    if (r) { fprintf(stderr, "could not map the queue: 0x%08x\n", r); return 1; }
    auto *queue = reinterpret_cast<IODataQueueMemory *>(addr);

    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);
    uint64_t on = 1;
    r = IOConnectCallScalarMethod(con, kTHCMethodSetMultitouch, &on, 1, nullptr, nullptr);
    if (r) { fprintf(stderr, "could not switch to multi-touch: 0x%08x\n", r); return 1; }
    printf("Recording for %d seconds. Touch the screen now.\n", seconds);
    fflush(stdout);

    std::vector<uint8_t> buf(info.max_report_size);
    std::map<int, std::pair<int, uint32_t>> seen;   // id -> count, largest
    start = std::chrono::steady_clock::now();
    auto end = start + std::chrono::seconds(seconds);
    while (!stop_now && std::chrono::steady_clock::now() < end) {
        while (IODataQueueDataAvailable(queue)) {
            uint32_t n = (uint32_t)buf.size();
            if (IODataQueueDequeue(queue, buf.data(), &n) != kIOReturnSuccess) break;
            put(buf.data(), n);
            if (n) { auto &s = seen[buf[0]]; s.first++; if (n > s.second) s.second = n; }
        }
        usleep(2000);
    }
    on = 0;
    r = IOConnectCallScalarMethod(con, kTHCMethodSetMultitouch, &on, 1, nullptr, nullptr);
    printf("back to one finger: 0x%08x\n", r);
    IOServiceClose(con);
    fclose(f);
    chmod(argv[2], 0644);
    if (seen.empty()) printf("no reports\n");
    for (auto &s : seen) printf("report 0x%02x: %d times, up to %u bytes\n", s.first, s.second.first, s.second.second);
    return 0;
}
