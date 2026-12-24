#include "hooks.h"

#include <dlfcn.h>
#include <fcntl.h>
#include <mach-o/loader.h>
#include <sys/mman.h>
#include <unistd.h>

#include <atomic>
#include <cerrno>
#include <cstring>

#include "csp_layout.h"
#include "log.h"

namespace turbo::gen {
struct Page {
    uint64_t address;
    const unsigned char* patched;
};
struct Entry {
    const char* name;
    uint64_t address;
    const unsigned char* trampoline;  // starts with the 12 bytes the redirect took the place of
};
struct Used {
    const char* name;
    uint64_t address;
};
}  // namespace turbo::gen
#include "hooks_gen.h"

namespace turbo {
namespace {

constexpr uint64_t kBase = 0x100000000;
constexpr size_t kPage = 0x4000;
constexpr int kEntryCount = sizeof gen::kEntries / sizeof *gen::kEntries;

std::atomic<const void*>* g_slots = nullptr;
const void* g_ours[kEntryCount] = {};
uint32_t g_feature[kEntryCount] = {};
bool g_always[kEntryCount] = {};
uint32_t g_chosen = kBrushes | kLiquify | kPreview;
bool g_enabled = false;

bool sameBuild(const mach_header_64* image) {
    auto* p = reinterpret_cast<const char*>(image + 1);
    for (uint32_t i = 0; i < image->ncmds; ++i) {
        auto* lc = reinterpret_cast<const load_command*>(p);
        if (lc->cmd == LC_UUID) return !memcmp(reinterpret_cast<const uuid_command*>(lc)->uuid, gen::kUuid, 16);
        p += lc->cmdsize;
    }
    return false;
}

// The page in memory must equal our copy everywhere except at the redirected entries.
bool pageMatches(const char* live, const gen::Page& page) {
    unsigned char expected[kPage];
    memcpy(expected, page.patched, kPage);
    for (const auto& e : gen::kEntries)
        if ((e.address & ~(kPage - 1)) == page.address) memcpy(expected + (e.address - page.address), e.trampoline, 12);
    return !memcmp(live, expected, kPage);
}

bool slotsAreFree(const uint64_t* slots) {
    for (int i = 0; i < kEntryCount; ++i)
        if (slots[i]) return false;
    return true;
}

struct OwnFile {
    int fd = -1;
    const unsigned char* image = nullptr;
};

const OwnFile& ownFile() {
    static const OwnFile file = [] {
        Dl_info self{};
        if (!dladdr(reinterpret_cast<const void*>(&ownFile), &self)) return OwnFile{};
        const int fd = open(self.dli_fname, O_RDONLY | O_CLOEXEC);
        if (fd < 0) logf("cannot open the plug-in's own file: %s", strerror(errno));
        return OwnFile{fd, static_cast<const unsigned char*>(self.dli_fbase)};
    }();
    return file;
}

bool mapPages(char* base) {
    const auto [fd, image] = ownFile();
    if (fd < 0) return false;
    bool ok = true;
    for (const auto& page : gen::kPages) {
        const off_t offset = page.patched - image;
        void* where = base + (page.address - kBase);
        if (mmap(where, kPage, PROT_READ | PROT_EXEC, MAP_FIXED | MAP_PRIVATE, fd, offset) != where) {
            logf("page %#llx: %s", page.address, strerror(errno));
            ok = false;
            break;  // pages already mapped keep working: every slot has a valid target
        }
    }
    return ok;
}

}  // namespace

bool openOwnFile() { return ownFile().fd >= 0; }

void* used(const mach_header_64* image, const char* name) {
    static const bool known = sameBuild(image);
    if (!known) return nullptr;
    for (const auto& u : gen::kUsed)
        if (!strcmp(u.name, name)) return const_cast<char*>(reinterpret_cast<const char*>(image)) + (u.address - kBase);
    return nullptr;
}

void* original(const char* name) {
    for (const auto& e : gen::kEntries)
        if (!strcmp(e.name, name)) return const_cast<unsigned char*>(e.trampoline);
    return nullptr;
}

bool installHooks(const mach_header_64* image, const Replacement* list, int count) {
    static bool installed = false;
    if (installed) return true;
    if (g_slots) return false;  // an earlier attempt failed half-way
    if (!sameBuild(image)) {
        logf("different CSP build, staying idle");
        return false;
    }
    char* base = const_cast<char*>(reinterpret_cast<const char*>(image));
    for (const auto& page : gen::kPages)
        if (!pageMatches(base + (page.address - kBase), page)) {
            logf("page %#llx differs from the expected code, staying idle", page.address);
            return false;
        }
    auto* slots = reinterpret_cast<uint64_t*>(base + (gen::kSlots - kBase));
    if (!slotsAreFree(slots)) {
        logf("slot area is in use, staying idle");
        return false;
    }
    g_slots = reinterpret_cast<std::atomic<const void*>*>(slots);
    for (int i = 0; i < kEntryCount; ++i) {
        const auto& e = gen::kEntries[i];
        turbo_resume[i] = reinterpret_cast<uint64_t>(base + (e.address - kBase) + 12);
        g_ours[i] = e.trampoline;
        for (int k = 0; k < count; ++k)
            if (!strcmp(list[k].name, e.name)) {
                g_ours[i] = list[k].function;
                g_feature[i] = list[k].feature;
                g_always[i] = list[k].always;
            }
        g_slots[i].store(e.trampoline);
    }
    csp::g_image = base;
    if (!mapPages(base)) return false;
    enableHooks(true);
    logf("installed %d redirects", kEntryCount);
    return installed = true;
}

void enableHooks(bool on) {
    g_enabled = on;
    if (!g_slots) return;
    for (int i = 0; i < kEntryCount; ++i) {
        const bool ours = g_always[i] || (on && (g_feature[i] & g_chosen));
        g_slots[i].store(ours ? g_ours[i] : gen::kEntries[i].trampoline);
    }
}

void chooseFeatures(uint32_t features) {
    g_chosen = features;
    enableHooks(g_enabled);
}

}  // namespace turbo
