// slang-ir-remove-unused-resource-params.cpp

#include "slang-ir-remove-unused-resource-params.h"

#include "slang-ir-dce.h"

#include "slang/ir/slang-ir-insts.h"
#include "slang/ir/slang-ir-util.h"
#include "slang/ir/slang-ir.h"

namespace Slang
{
static bool isRemovableResourceParamType(IRType* type)
{
    return isImageSamplerOrAccelerationStructureType(type) || isResourceType(type);
}

// Every use of `func` must be the callee operand of a call; otherwise its signature can't change.
static bool collectCalls(IRFunc* func, List<IRCall*>& outCalls)
{
    for (auto use = func->firstUse; use; use = use->nextUse)
    {
        auto call = as<IRCall>(use->getUser());
        if (!call || call->getCalleeUse() != use)
            return false;
        outCalls.add(call);
    }
    return true;
}

static bool processFunc(IRFunc* func)
{
    if (!func->getFirstBlock() || isShaderOrCudaKernelEntryPoint(func) ||
        func->findDecoration<IREntryPointDecoration>() || func->findDecoration<IRKeepAliveDecoration>() ||
        func->findDecoration<IRTargetIntrinsicDecoration>() ||
        // `__intrinsic_asm` bodies reference parameters as `$N` text, not as IR uses.
        hasGenericAssemblyImplementation(func))
        return false;

    List<UInt> deadIndices;
    List<IRParam*> deadParams;
    UInt index = 0;
    for (auto param : func->getParams())
    {
        if (!param->firstUse && isRemovableResourceParamType(param->getDataType()))
        {
            deadIndices.add(index);
            deadParams.add(param);
        }
        index++;
    }
    if (deadParams.getCount() == 0)
        return false;

    List<IRCall*> calls;
    if (!collectCalls(func, calls))
        return false;

    IRBuilder builder(func);
    for (auto call : calls)
    {
        List<IRInst*> args;
        UInt argIndex = 0;
        for (UInt i = 0; i < call->getArgCount(); i++)
        {
            if (argIndex < (UInt)deadIndices.getCount() && deadIndices[argIndex] == i)
            {
                argIndex++;
                continue;
            }
            args.add(call->getArg(i));
        }
        builder.setInsertBefore(call);
        auto newCall = builder.emitCallInst(call->getFullType(), func, args);
        call->transferDecorationsTo(newCall);
        call->replaceUsesWith(newCall);
        call->removeAndDeallocate();
    }
    for (auto param : deadParams)
        param->removeAndDeallocate();
    fixUpFuncType(func);
    return true;
}

void removeUnusedResourceParams(IRModule* module)
{
    // Removing an argument can leave a caller's own parameter unused, so iterate. DCE first so
    // that uses by dead instructions (e.g. a struct rebuilt from split resource fields) don't
    // keep a parameter alive.
    // The DCE is per function body: a module-wide DCE would also delete dead stores to private
    // globals on one target only (e.g. Unity's `unity_InstanceID`), changing which cbuffers it binds.
    for (bool changed = true; changed;)
    {
        for (auto inst : module->getGlobalInsts())
        {
            if (auto func = as<IRFunc>(inst))
            {
                if (func->getFirstBlock())
                    eliminateDeadCode(func);
            }
        }
        changed = false;
        for (auto inst : module->getGlobalInsts())
        {
            if (auto func = as<IRFunc>(inst))
                changed |= processFunc(func);
        }
    }

    // DCE keeps shader parameters alive; the SPIR-V emitter only emits referenced globals but the
    // WGSL emitter emits every one. Drop unreferenced resource parameters so both bind the same set.
    List<IRInst*> unusedGlobals;
    for (auto inst : module->getGlobalInsts())
    {
        // Textures and samplers only: buffers (including cbuffers) are left to the existing rules.
        if (as<IRGlobalParam>(inst) && !inst->firstUse &&
            isImageSamplerOrAccelerationStructureType(inst->getDataType()) &&
            !inst->findDecoration<IRKeepAliveDecoration>())
            unusedGlobals.add(inst);
    }
    for (auto inst : unusedGlobals)
        inst->removeAndDeallocate();
}
} // namespace Slang
