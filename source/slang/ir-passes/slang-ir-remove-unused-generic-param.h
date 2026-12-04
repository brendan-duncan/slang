// slang-ir-remove-unused-generic-param.h
#pragma once

#include "core/slang-list.h"

namespace Slang
{
struct IRInst;
struct IRModule;

/// Remove generic parameters that a generic struct or class type does not use.
/// If `outChangedValues` is given, it receives every replacement value and every generic that lost
/// parameters, so callers can find the code that was affected through their uses. A value recorded
/// early may be removed later in the same call; such an entry has no uses.
bool removeUnusedGenericParam(IRModule* module, List<IRInst*>* outChangedValues = nullptr);
} // namespace Slang
