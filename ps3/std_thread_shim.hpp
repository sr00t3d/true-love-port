// Funções std:: ausentes no libstdc++ do PPU (PS3/PSL1GHT, sem
// C99 completo no newlib): o núcleo usa std::snprintf, std::lround,
// std::stoi e std::to_string(double). Aqui elas são definidas
// sobre as funções C do console. Só entra no build PS3 (-include
// no Makefile); Linux/PS4 não veem este arquivo.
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

// Stubs fracos para o std::filesystem do libstdc++ do PPU, que
// referencia chamadas POSIX que o lv2 não tem. O núcleo só usa
// is_regular_file/copy_file/remove/rename; symlink e amigos nunca
// são chamados no console.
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
