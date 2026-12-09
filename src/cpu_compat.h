#pragma once

// This check belongs to the baseline-compiled CLI, before calling the optimized
// ggml CPU library. The companion is compiled without these optional ISA flags.
#if defined(POACHICKEN_AVX2_BUILD) && (defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86))
#ifdef _MSC_VER
#include <intrin.h>
#else
#include <cpuid.h>
#endif

inline bool supportsCpuBackend() {
    unsigned ecx = 0, ebx7 = 0;
#ifdef _MSC_VER
    int regs[4];
    __cpuid(regs, 0);
    if (regs[0] < 7) return false;
    __cpuidex(regs, 1, 0);
    ecx = static_cast<unsigned>(regs[2]);
    if (!(ecx & (1u << 27)) || (_xgetbv(0) & 6) != 6) return false;
    __cpuidex(regs, 7, 0);
    ebx7 = static_cast<unsigned>(regs[1]);
#else
    // The compiler's AVX2 probe includes OS support for saving YMM registers.
    if (!__builtin_cpu_supports("avx2")) return false;
    unsigned eax, ebx, edx;
    if (!__get_cpuid(1, &eax, &ebx, &ecx, &edx)) return false;
    unsigned ecx7;
    if (!__get_cpuid_count(7, 0, &eax, &ebx7, &ecx7, &edx)) return false;
#endif
    unsigned required1 = 1u << 28; // AVX
    unsigned required7 = 1u << 5;  // AVX2
#ifdef POACHICKEN_CPU_F16C
    required1 |= 1u << 29;
#endif
#ifdef POACHICKEN_CPU_FMA
    required1 |= 1u << 12;
#endif
#ifdef POACHICKEN_CPU_SSE42
    required1 |= 1u << 20;
#endif
#ifdef POACHICKEN_CPU_BMI2
    required7 |= 1u << 8;
#endif
    return (ecx & required1) == required1 && (ebx7 & required7) == required7;
}
#else
inline bool supportsCpuBackend() { return true; }
#endif
