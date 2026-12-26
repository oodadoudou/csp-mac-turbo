#include "swatch_strip.h"

#include <algorithm>
#include <cmath>

#include "language.h"
#include "settings.h"

using namespace turbo;
using namespace turbo::look;

namespace {

constexpr CGFloat kHead = layout::kSwatchHead, kButton = 26, kBetween = 14;
NSString *const kKept = @"pickerKept", *const kPainted = @"pickerPainted", *const kRecent = @"pickerRecent";

long packed(Rgb c) { return std::lround(c.r * 255) << 16 | std::lround(c.g * 255) << 8 | std::lround(c.b * 255); }
Rgb unpacked(long v) { return {(v >> 16 & 255) / 255.0, (v >> 8 & 255) / 255.0, (v & 255) / 255.0}; }

std::vector<Rgb> load(NSString* key) {
    std::vector<Rgb> colours;
    for (id value in [settingsStore() arrayForKey:key])
        if ([value isKindOfClass:NSNumber.class] && colours.size() < kMostSwatches) colours.push_back(unpacked([value longValue]));
    return colours;
}

void save(const std::vector<Rgb>& colours, NSString* key) {
    NSMutableArray* values = [NSMutableArray array];
    for (Rgb c : colours) [values addObject:@(packed(c))];
    [settingsStore() setObject:values forKey:key];
}

std::vector<Rgb> without(const std::vector<Rgb>& colours, Rgb unwanted) {
    std::vector<Rgb> rest;
    std::copy_if(colours.begin(), colours.end(), std::back_inserter(rest), [&](Rgb c) { return packed(c) != packed(unwanted); });
    return rest;
}

}  // namespace

// A word that is underlined while its colours are shown.
@interface CSPMTTab : NSButton
@property(nonatomic) bool chosen;
@end
@implementation CSPMTTab
- (void)setChosen:(bool)chosen {
    _chosen = chosen;
    self.accessibilityValue = @(chosen);
    self.needsDisplay = YES;
}
- (NSDictionary*)style {
    return @{NSFontAttributeName : [NSFont systemFontOfSize:12], NSForegroundColorAttributeName : [text(self) colorWithAlphaComponent:_chosen ? 1 : 0.55]};
}
- (NSSize)intrinsicContentSize { return NSMakeSize(std::ceil([self.title sizeWithAttributes:self.style].width), kHead); }
- (void)drawRect:(NSRect)dirty {
    const NSSize size = [self.title sizeWithAttributes:self.style];
    [self.title drawAtPoint:NSMakePoint(0, std::round((self.bounds.size.height - size.height) / 2)) withAttributes:self.style];
    if (!_chosen) return;
    [text(self) setFill];
    NSRectFill(NSMakeRect(0, self.isFlipped ? self.bounds.size.height - 4 : 2.5, size.width, 1.5));
}
@end

@implementation CSPMTSwatchStrip {
    Rgb _colour;
    CSPMTSwatches *_kept, *_painted;
    CSPMTTab *_keptTab, *_paintedTab;
    CSPMTIconButton* _keep;
}

- (instancetype)initWithFrame:(NSRect)frame {
    if (!(self = [super initWithFrame:frame])) return nil;
    _kept = [CSPMTSwatches new];
    _painted = [CSPMTSwatches new];
    _kept->colours = load(kKept);
    _painted->colours = load(kPainted);
    __weak CSPMTSwatchStrip* weak = self;
    _kept->onPick = _painted->onPick = [weak](Rgb c) { CSPMTSwatchStrip* me = weak; me->onPick(c); };
    _kept->onRemove = [weak](size_t i) { CSPMTSwatchStrip* me = weak; [me setKept:without(me->_kept->colours, me->_kept->colours[i])]; };
    _keep = [CSPMTIconButton buttonWithImage:[NSImage new] target:self action:@selector(keep)];
    _keep.bordered = NO;
    _keep.refusesFirstResponder = YES;
    _keptTab = [CSPMTTab buttonWithTitle:@"" target:self action:@selector(showKept)];
    _paintedTab = [CSPMTTab buttonWithTitle:@"" target:self action:@selector(showPainted)];
    for (NSButton* tab in @[ _keptTab, _paintedTab ]) tab.bordered = NO, tab.refusesFirstResponder = YES;
    for (NSView* view in @[ _kept, _painted, _keep, _keptTab, _paintedTab ]) [self addSubview:view];
    [self choose:[settingsStore() boolForKey:kRecent]];
    return self;
}

- (void)showKept { [self choose:false]; }
- (void)showPainted { [self choose:true]; }
- (void)choose:(bool)recent {
    [settingsStore() setBool:recent forKey:kRecent];
    _kept.hidden = recent;
    _painted.hidden = !recent;
    _keptTab.chosen = !recent;
    _paintedTab.chosen = recent;
}

- (void)applyLanguage {
    _keptTab.title = say(@"色板", @"Palette");
    _paintedTab.title = say(@"历史", @"Recent");
    NSString* name = say(@"存到色板", @"Add to palette");
    _keep.image = [NSImage imageWithSystemSymbolName:@"plus" accessibilityDescription:name];
    _keep.toolTip = _keep.accessibilityLabel = name;
}

- (void)fit:(const layout::Parts&)parts {
    self.frame = rect(parts.swatches);
    const CGFloat width = parts.swatches.w, head = parts.swatches.h - kHead;
    for (CSPMTSwatches* view in @[ _kept, _painted ]) {
        view->columns = parts.columns;
        view->rows = parts.swatchRows;
        view.frame = NSMakeRect(0, 0, width, head);
        view.needsDisplay = YES;
    }
    [self update];
    _keep.frame = NSMakeRect(width - kButton, head, kButton, kButton);
    CGFloat x = 0;
    for (CSPMTTab* tab in @[ _keptTab, _paintedTab ]) {
        tab.frame = NSMakeRect(x, head, tab.intrinsicContentSize.width, kHead);
        x = NSMaxX(tab.frame) + kBetween;
    }
}

- (void)show:(Rgb)colour {
    _colour = colour;
    [self update];
}

- (void)update {
    const auto& kept = _kept->colours;
    const bool known = std::any_of(kept.begin(), kept.end(), [&](Rgb c) { return packed(c) == packed(_colour); });
    _keep.enabled = !known && kept.size() < std::min(size_t(_kept->columns * _kept->rows), kMostSwatches);
}

- (void)setKept:(std::vector<Rgb>)colours {
    _kept->colours = colours;
    _kept.needsDisplay = YES;
    save(colours, kKept);
    [self update];
}

- (void)keep {
    std::vector<Rgb> colours = without(_kept->colours, _colour);
    colours.push_back(_colour);
    [self setKept:colours];
    [self choose:false];
}

// The latest comes first.
- (void)painted:(Rgb)colour {
    const auto& before = _painted->colours;
    if (!before.empty() && packed(before.front()) == packed(colour)) return;
    std::vector<Rgb> colours = without(before, colour);
    colours.insert(colours.begin(), colour);
    if (colours.size() > kMostSwatches) colours.pop_back();
    _painted->colours = colours;
    _painted.needsDisplay = YES;
    save(colours, kPainted);
}
@end
