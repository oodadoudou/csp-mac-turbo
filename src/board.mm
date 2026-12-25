#include "board.h"

#include <mach-o/dyld.h>
#include <objc/runtime.h>

#include "csp_layout.h"
#include "hooks.h"

namespace turbo {
namespace {

using csp::at;
using csp::Rect;

constexpr int kDeepest = 64, kMostChildren = 4096;  // a tree that exceeds this is not what it seems

struct Part {
    void* raw;
    struct Link {
        Link *previous, *next;
        void* part;
    };
    bool is(const void* table) const { return at<const void*>(raw, 0) == table; }
    const Link* end() const { return &at<Link>(raw, 0x38); }
    const Link* first() const { return at<Link*>(raw, 0x40); }
    Rect frame() const { return at<Rect>(raw, 0xb8); }  // in the part that holds it
    bool shown() const { return at<int>(raw, 0xd4) != 0; }
};

const void* table(const char* name) { return used(reinterpret_cast<const mach_header_64*>(_dyld_get_image_header(0)), name); }

struct Search {
    const void *canvas, *documents;
    std::vector<Rect> found = {};

    // Brush previews are canvases too; only those among the documents count.
    void visit(Part part, int x, int y, Rect clip, bool inDocuments, int depth) {
        if (!part.shown() || depth > kDeepest) return;
        const Rect frame = part.frame(), place = {frame.left + x, frame.top + y, frame.right + x, frame.bottom + y}, visible = place.within(clip);
        if (visible.left >= visible.right || visible.top >= visible.bottom) return;
        if (inDocuments && part.is(canvas)) return found.push_back(visible);
        inDocuments |= part.is(documents);
        int count = 0;
        for (const Part::Link* link = part.first(); link != part.end() && ++count < kMostChildren; link = link->next)
            if (link->part) visit({link->part}, place.left, place.top, visible, inDocuments, depth + 1);
    }
};

// The part that fills the window.
void* root(NSWindow* window) {
    static const Class type = NSClassFromString(@"PWLegacyWindowControllerMac");
    static const Ivar link = type ? class_getInstanceVariable(type, "m_pLegacyWindowObject") : nullptr;
    NSWindowController* controller = window.windowController;
    if (!link || ![controller isKindOfClass:type]) return nullptr;
    void* object = at<void*>((__bridge void*)controller, ivar_getOffset(link));
    static const void* const windowTable = table("windowTable");
    void* cspWindow = object ? at<void*>(object, 0xa8) : nullptr;
    return cspWindow && at<const void*>(cspWindow, 0) == windowTable ? at<void*>(cspWindow, 0x260) : nullptr;
}

}  // namespace

bool hasParts() {
    static const bool known = table("windowTable") && table("documentsTable") && table("canvasTable");
    return known;
}

std::vector<NSRect> shownCanvases(NSWindow* window) {
    void* top = hasParts() ? root(window) : nullptr;
    if (!top) return {};
    static const Search start = {table("canvasTable"), table("documentsTable")};
    Search search = start;
    const NSRect bounds = window.contentView.bounds;
    search.visit({top}, 0, 0, {0, 0, int(NSWidth(bounds)), int(NSHeight(bounds))}, false, 0);
    std::vector<NSRect> places;
    for (const Rect& r : search.found) {
        const CGFloat y = window.contentView.flipped ? r.top : NSHeight(bounds) - r.bottom;
        places.push_back(NSMakeRect(r.left, y, r.right - r.left, r.bottom - r.top));
    }
    return places;
}

}  // namespace turbo
