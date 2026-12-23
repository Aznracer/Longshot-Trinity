// The few words of doctest the two checks here use (TEST_CASE, SUBCASE one deep, CHECK, REQUIRE), so they need no library
#pragma once
#include <cstdio>
#include <cstdlib>
#include <sstream>
#include <vector>
struct CheckCase { const char* name; void (*run)(); };
inline std::vector<CheckCase>& check_cases() { static std::vector<CheckCase> v; return v; }
inline int check_bad = 0, check_sub = 0, check_subs = 0;
struct CheckAdd { CheckAdd(const char* n, void (*f)()) { check_cases().push_back({n, f}); } };
inline bool check_failed(const char* file, int line, const char* what, const std::string& why) {
    if (check_bad++ < 20) printf("%s:%d: %s %s\n", file, line, what, why.c_str());
    return true;
}
#define CHECK_CAT2(a, b) a##b
#define CHECK_CAT(a, b) CHECK_CAT2(a, b)
#define TEST_CASE_(n, f) static void f(); static CheckAdd CHECK_CAT(f, _add)(n, f); static void f()
#define TEST_CASE(n) TEST_CASE_(n, CHECK_CAT(case_, __LINE__))
#define SUBCASE(n) if (check_subs++ == check_sub)
#define CHECK_MESSAGE(x, m) do { if (!(x)) { std::ostringstream o_; o_ << m; check_failed(__FILE__, __LINE__, #x, o_.str()); } } while (0)
#define CHECK(...) do { if (!(__VA_ARGS__)) check_failed(__FILE__, __LINE__, #__VA_ARGS__, ""); } while (0)
#define CHECK_FALSE(...) CHECK(!(__VA_ARGS__))
#define REQUIRE(...) do { if (!(__VA_ARGS__)) { check_failed(__FILE__, __LINE__, #__VA_ARGS__, ""); return; } } while (0)
int main() {
    for (const CheckCase& c : check_cases())
        for (check_sub = 0; check_subs = 0, c.run(), ++check_sub < check_subs;) {}
    printf("%zu cases, %d failures\n", check_cases().size(), check_bad);
    return check_bad != 0;
}
