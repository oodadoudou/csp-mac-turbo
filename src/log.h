#pragma once
namespace turbo {
void logf(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
const char* dataDir();
}
