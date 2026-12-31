// Runs a program as if the processor were an older one. Windows only.
#pragma once
#include "isa.hpp"
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

struct Run {
    std::vector<std::string> command; // the program and what it gets
    const Cpu *cpu = nullptr;
    bool all = false; // go on after the first place, and list each one
    std::filesystem::path symbols;
};
// The exit code. TELL prints, WRONG prints a reason and gives 2.
int runAs(const Run &run, const std::function<void(const std::string &)> &tell,
          const std::function<int(const std::string &)> &wrong);
