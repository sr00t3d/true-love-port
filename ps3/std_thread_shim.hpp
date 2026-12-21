// std:: functions missing from the PPU libstdc++ (PS3/PSL1GHT, no
// full C99 in newlib): the core uses std::snprintf, std::lround,
// std::stoi and std::to_string(double). They are defined here on
// top of the console C functions. Only enters the PS3 build
// (-include in the Makefile); Linux/PS4 never see this file.
#pragma once
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace std {
template <typename... Args>
inline int snprintf(char* buf, std::size_t n, const char* fmt, Args... args) {
    return ::snprintf(buf, n, fmt, args...);
}
inline long lround(double x) { return ::lround(x); }
inline long long llround(double x) { return ::llround(x); }
inline int stoi(const std::string& s) {
    return int(std::strtol(s.c_str(), nullptr, 10));
}
inline std::string to_string(double v) {
    char buf[64];
    ::snprintf(buf, sizeof(buf), "%f", v);
    return buf;
}
}  // namespace std

// Weak stubs for the PPU libstdc++ std::filesystem, which
// references POSIX calls lv2 does not have. The core only uses
// is_regular_file/copy_file/remove/rename; symlink and friends are
// never called on the console.
#include <cerrno>
#include <sys/stat.h>
#include <unistd.h>
extern "C" {
__attribute__((weak)) int symlink(const char*, const char*) {
    errno = ENOSYS; return -1;
}
__attribute__((weak)) ssize_t readlink(const char*, char*, size_t) {
    errno = ENOSYS; return -1;
}
__attribute__((weak)) long pathconf(const char*, int) {
    errno = ENOSYS; return -1;
}
__attribute__((weak)) int fchmod(int, mode_t) {
    errno = ENOSYS; return -1;
}
}
