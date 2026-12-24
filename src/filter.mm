#import <Foundation/Foundation.h>

#include "log.h"
#include "triglav_abi.h"

// CSP loads this bundle as a filter module. PRO never lists third-party filters, so the module only has to answer
// correctly: a failed answer brings up a warning at every launch.
namespace turbo {
namespace {

using namespace triglav;

Int describeModule(const Server& s) {
    if (!s.moduleInitialize || !s.strings) return kFailed;
    static constexpr char kId[] = "5C1B6B0E-7C0B-4C39-9E0B-3D9E1B0C7A52";
    String id = nullptr;
    s.strings->createWithAscii(&id, kId, sizeof kId - 1);
    if (!id) return kFailed;
    s.moduleInitialize->setModuleID(s.host, id);
    s.moduleInitialize->setModuleKind(s.host, kModuleKindFilter);
    s.strings->release(id);
    return kSuccess;
}

}  // namespace
}  // namespace turbo

extern "C" __attribute__((visibility("default"))) void TriglavPluginCall(triglav::Int* result, triglav::Ptr*, triglav::Int selector,
                                                                         const triglav::Server* server, triglav::Ptr) {
    using namespace triglav;
    if (!result) return;
    *result = kFailed;
    if (selector == kModuleInitialize && server) *result = turbo::describeModule(*server);
    if (selector == kModuleTerminate) *result = kSuccess;
}
