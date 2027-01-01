// What names and messages in a file say about CPU checks
#include "analysis.hpp"
#include <cctype>
#include <cstring>

bool Analysis::featImport(const string &s0) {
    string s;
    for (char c : s0)
        s += (char)tolower((unsigned char)c);
    for (const char *k :
         {"cpu_flags",        "cpu_has",        "cpu_is",       "cpuid",      "cpu_feature",
          "cpu_support",      "cpu_caps",       "cpufeature",   "hassse",     "hasavx",
          "has_avx",          "has_sse",        "cpuinfo",      "cpu_info",   "checkhardwaresupport",
          "instruction_set",  "instructionset", "simdlevel",    "simd_level", "supportsavx",
          "supports_avx",     "supportssse",    "supports_sse", "isa_level",  "chosentarget",
          "supportedtargets", "havesse",        "have_sse",     "haveavx",    "have_avx",
          "mmx_level",        "has_simd",       "hassimd",      "simdsupport"})
        if (s.find(k) != string::npos)
            return true;
    if (s.find("cpu") != string::npos && s0[0] != '?' && s0.rfind("_Z", 0) != 0) {
        bool other = false;
        for (const char *k : {"count",  "num",   "affin",  "usage", "time",   "load",    "freq",
                              "temp",   "clock", "core",   "node",  "getcpu", "cpuset",  "percent",
                              "thread", "mem",   "device", "_id",   "torch",  "per_cpu", "cpus"})
            other |= s.find(k) != string::npos;
        if (!other)
            return true;
    }
    // C++ names that say cpu and also what about it
    if (s.find("cpu") != string::npos)
        for (const char *k : {"avx", "sse", "x86", "f16c", "popcnt", "flag", "feature", "caps", "isa_"})
            if (s.find(k) != string::npos)
                return true;
    return asksWindows(s0) || s0 == "GetEnabledXStateFeatures" || s0 == "GetXStateFeaturesMask" ||
           s0 == "RtlGetEnabledExtendedFeatures";
}

// Programs, drivers and what both are built on have a name of their own for the same function
bool Analysis::asksWindows(const string &s) {
    return s == "IsProcessorFeaturePresent" || s == "ExIsProcessorFeaturePresent" ||
           s == "RtlIsProcessorFeaturePresent";
}

// the export's own name says which CPU it is for, so its caller has to check
bool Analysis::namesCpu(const string &s0) {
    string s;
    for (char c : s0)
        s += (char)tolower((unsigned char)c);
    for (const char *k : {"avx",     "sse4",   "sse_4", "ssse3",   "popcnt",  "lzcnt",       "aesni",
                          "shani",   "sha_ni", "clmul", "bmi1",    "bmi2",    "fma3",        "x86_64_v",
                          "x86_fma", "_fma_",  "f16c",  "haswell", "skylake", "sandybridge", "icelake"})
        if (s.find(k) != string::npos)
            return true;
    // lambdas and templates of the standard library are exported by accident, their callers are in the
    // file
    if (s0.find("<lambda") != string::npos || (s0.rfind("??$", 0) == 0 && s0.find("@std@@") != string::npos))
        return true;
    // crc32cHw, crc32_hw
    for (const char *k : {"Hw", "_hw", "HW"})
        for (size_t p = s0.find(k); p != string::npos; p = s0.find(k, p + 1)) {
            char z = p + strlen(k) < s0.size() ? s0[p + strlen(k)] : 0;
            if (!(z >= 'a' && z <= 'z') && (k[0] != 'H' || (p && s0[p - 1] >= 'a' && s0[p - 1] <= 'z')))
                return true;
        }
    return false;
}

// .NET programs check the CPU when they start and stop with this message
bool Analysis::stopsPolitely() {
    string s;
    auto hit = [&] {
        if (s.size() < 12)
            return false;
        auto has = [&](std::initializer_list<const char *> l) {
            for (auto k : l)
                if (s.find(k) != string::npos)
                    return true;
            return false;
        };
        return has({"required instruction"});
    };
    for (auto &z : image.s)
        for (int step : {1, 2})
            for (int o = 0; !z.x && o < step; o++) {
                const u8 *p = image.at(z.va, std::min(z.vsz, z.rsz));
                s.clear();
                for (u32 k = o; p && k + step <= std::min(z.vsz, z.rsz); k += step) {
                    if (p[k] >= 32 && p[k] < 127 && (step == 1 || !p[k + 1]))
                        s += (char)tolower(p[k]);
                    else {
                        if (hit())
                            return true;
                        s.clear();
                    }
                }
            }
    return false;
}

bool Analysis::startExport(const string &s) {
    return s.rfind("PyInit_", 0) == 0 || s.rfind("napi_register", 0) == 0;
}
