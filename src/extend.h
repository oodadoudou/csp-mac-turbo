#pragma once
#import <objc/runtime.h>

namespace turbo {
// Replaces a method for this class only, also where it is inherited. `original` runs what was there before.
template <class F>
void extend(Class type, SEL selector, F& original, F replacement) {
    const Method method = class_getInstanceMethod(type, selector);
    original = reinterpret_cast<F>(method_getImplementation(method));
    if (!class_addMethod(type, selector, reinterpret_cast<IMP>(replacement), method_getTypeEncoding(method)))
        method_setImplementation(method, reinterpret_cast<IMP>(replacement));
}
}  // namespace turbo
