#include "log.h"

#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <string>
#include <sys/stat.h>
#include <sys/time.h>
#include <ctime>
#include <unistd.h>

namespace turbo {

const char* dataDir() {
    static const std::string dir = [] {
        const char* home = getenv("HOME");
        std::string d = std::string(home ? home : "/tmp") + "/Library/Application Support/CSPMacTurbo";
        mkdir(d.c_str(), 0755);
        return d;
    }();
    return dir.c_str();
}

namespace {

constexpr off_t kLogLimit = 1 << 20;

FILE* openLog() {  // starts over once the file has grown past the limit
    const std::string path = std::string(dataDir()) + "/turbo.log";
    struct stat info;
    const bool full = stat(path.c_str(), &info) == 0 && info.st_size > kLogLimit;
    return fopen(path.c_str(), full ? "w" : "a");
}

}  // namespace

void logf(const char* fmt, ...) {
    static std::mutex m;
    std::lock_guard<std::mutex> lock(m);
    static FILE* f = openLog();
    if (!f) return;
    timeval tv;
    gettimeofday(&tv, nullptr);
    char stamp[32];
    tm t;
    localtime_r(&tv.tv_sec, &t);
    strftime(stamp, sizeof stamp, "%m-%d %H:%M:%S", &t);
    fprintf(f, "%s.%03d [%d] ", stamp, (int)(tv.tv_usec / 1000), getpid());
    va_list ap;
    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);
    fputc('\n', f);
    fflush(f);
}

}  // namespace turbo
