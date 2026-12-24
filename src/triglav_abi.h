#pragma once
// Minimal ABI of the CLIP STUDIO PAINT filter plug-in interface ("Triglav"), written from the documented
// layout so that CELSYS's own SDK headers do not have to live in this repository.
#include <cstdint>

namespace triglav {

using Int = long;
using Ptr = void*;
using Host = struct Host_*;
using String = struct String_*;

constexpr Int kSuccess = 0;
constexpr Int kFailed = -1;
constexpr Int kModuleKindFilter = 0x4380;

enum Selector : Int {
    kModuleInitialize = 0x0101,
    kModuleTerminate = 0x0102,
};

struct ModuleInitializeRecord {
    Int (*getHostVersion)(Int* version, Host);
    Int (*setModuleID)(Host, String);
    Int (*setModuleKind)(Host, Int kind);
};

struct StringService {
    Int (*createWithAscii)(String*, const char*, Int length);
    Int (*createWithUnicode)(String*, const uint16_t*, Int length);
    Ptr createWithLocalCode, createWithStringID, retain;
    Int (*release)(String);
};

struct Server {
    ModuleInitializeRecord* moduleInitialize;
    Ptr otherRecords[256 - 1];
    StringService* strings;
    Ptr otherServices[256 - 1];
    Host host;
};

}  // namespace triglav
