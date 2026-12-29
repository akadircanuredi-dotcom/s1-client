#pragma once

namespace VeyloraModules::CrashReporter
{
// Installs a minimal Windows unhandled exception filter that writes the exact
// faulting module/RVA, access-violation details, x64 registers, and a 24-frame
// stack trace to VeyloraCrash.log without heap allocations or dbghelp.
void Install();
} // namespace VeyloraModules::CrashReporter
