#pragma once

#include "core/slang-list.h"

namespace Slang
{
struct IRModule;
struct IRFunc;

/// Infer `ReadNone` and `NoSideEffect` for functions from their bodies and callees.
/// If `outChangedFuncs` is given, every function that gained a decoration is appended to it
/// (a function that gained both may appear twice).
bool propagateFuncProperties(
    IRModule* module,
    List<IRFunc*>* outChangedFuncs = nullptr);
bool propagatePropertiesForSingleFunc(IRModule* module, IRFunc* f);
} // namespace Slang
