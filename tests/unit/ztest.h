#pragma once

// Micro-framework de testes sem dependências externas. Mantém os testes do
// núcleo executáveis em qualquer ambiente com um compilador C++20 e integra
// com CTest (processo retorna != 0 em falha).

#include <cstdio>
#include <functional>
#include <string>
#include <vector>

namespace ztest {

struct Case {
    const char* name;
    std::function<void()> fn;
};

inline std::vector<Case>& registry() {
    static std::vector<Case> cases;
    return cases;
}

inline int failures = 0;
inline int checks = 0;
inline const char* currentCase = "";

struct Registrar {
    Registrar(const char* name, std::function<void()> fn) { registry().push_back({name, std::move(fn)}); }
};

inline void reportFailure(const char* file, int line, const std::string& message) {
    ++failures;
    std::fprintf(stderr, "FALHA [%s] %s:%d: %s\n", currentCase, file, line, message.c_str());
}

inline int runAll() {
    for (const auto& c : registry()) {
        currentCase = c.name;
        const int before = failures;
        c.fn();
        std::printf("%s %s\n", failures == before ? "ok  " : "FAIL", c.name);
    }
    std::printf("%d verificações, %d falhas\n", checks, failures);
    return failures == 0 ? 0 : 1;
}

} // namespace ztest

#define ZTEST(name)                                                                                          \
    static void ztest_fn_##name();                                                                           \
    static const ztest::Registrar ztest_reg_##name(#name, ztest_fn_##name);                                  \
    static void ztest_fn_##name()

#define ZCHECK(cond)                                                                                         \
    do {                                                                                                     \
        ++ztest::checks;                                                                                     \
        if (!(cond))                                                                                         \
            ztest::reportFailure(__FILE__, __LINE__, "condição falsa: " #cond);                              \
    } while (0)

#define ZCHECK_EQ(a, b)                                                                                      \
    do {                                                                                                     \
        ++ztest::checks;                                                                                     \
        if (!((a) == (b)))                                                                                   \
            ztest::reportFailure(__FILE__, __LINE__, "esperava igualdade: " #a " == " #b);                   \
    } while (0)

#define ZTEST_MAIN()                                                                                         \
    int main() {                                                                                             \
        return ztest::runAll();                                                                              \
    }
