#pragma once
#import <Foundation/Foundation.h>

namespace turbo {
bool inChinese();  // the panel's choice, otherwise the system's language
inline NSString* say(NSString* chinese, NSString* english) { return inChinese() ? chinese : english; }
}  // namespace turbo
