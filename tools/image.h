#pragma once
// Maps CSP's own machine code into a test process so it can serve as the reference.
#include <fcntl.h>
#include <libkern/OSCacheControl.h>
#include <mach-o/loader.h>
#include <mach/mach_time.h>
#include <pthread/qos.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>

constexpr uint64_t kBase = 0x100000000;

inline char* loadImage(const char* path) {
    int fd = open(path, O_RDONLY);
    struct stat st;
    if (fd < 0 || fstat(fd, &st)) { perror(path); exit(1); }
    auto* file = static_cast<char*>(mmap(nullptr, st.st_size, PROT_READ, MAP_PRIVATE, fd, 0));
    const auto* mh = reinterpret_cast<mach_header_64*>(file);
    const char* lc = file + sizeof *mh;
    size_t span = 0;
    for (uint32_t i = 0; i < mh->ncmds; ++i, lc += reinterpret_cast<const load_command*>(lc)->cmdsize) {
        const auto* seg = reinterpret_cast<const segment_command_64*>(lc);
        if (seg->cmd == LC_SEGMENT_64 && !strcmp(seg->segname, "__LINKEDIT")) span = seg->vmaddr - kBase;
    }
    auto* mem = static_cast<char*>(mmap(nullptr, span, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0));
    lc = file + sizeof *mh;
    uint64_t textSize = 0;
    for (uint32_t i = 0; i < mh->ncmds; ++i, lc += reinterpret_cast<const load_command*>(lc)->cmdsize) {
        const auto* seg = reinterpret_cast<const segment_command_64*>(lc);
        if (seg->cmd != LC_SEGMENT_64 || !seg->filesize || !strcmp(seg->segname, "__LINKEDIT")) continue;
        memcpy(mem + (seg->vmaddr - kBase), file + seg->fileoff, seg->filesize);
        if (!strcmp(seg->segname, "__TEXT")) textSize = seg->vmsize;
    }
    if (mprotect(mem, textSize, PROT_READ | PROT_EXEC)) { perror("mprotect"); exit(1); }
    sys_icache_invalidate(mem, textSize);
    return mem;
}

inline double nowMs() {
    static const double k = [] { mach_timebase_info_data_t t; mach_timebase_info(&t); return double(t.numer) / t.denom / 1e6; }();
    return mach_absolute_time() * k;
}
