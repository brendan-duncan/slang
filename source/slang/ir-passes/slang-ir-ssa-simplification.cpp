// slang-ir-ssa-simplification.cpp
#include "slang-ir-ssa-simplification.h"

#include "core/slang-performance-profiler.h"
#include "slang-ir-dce.h"
#include "slang-ir-deduplicate-generic-children.h"
#include "slang-ir-peephole.h"
#include "slang-ir-propagate-func-properties.h"
#include "slang-ir-redundancy-removal.h"
#include "slang-ir-remove-unused-generic-param.h"
#include "slang-ir-sccp.h"
#include "slang-ir-simplify-cfg.h"
#include "slang-ir-split-struct-vars.h"
#include "slang-ir-ssa.h"
#include "slang/ir/slang-ir-util.h"
#include "slang/ir/slang-ir.h"

namespace Slang
{
// Add to `dirtyFuncs` every top-level function or generic whose code may be affected by a change
// to `value`: `value` itself if it is one, every one that uses it, and, transitively, every one
// that uses a global instruction (a type, `specialize`, witness table, ...) that uses it. A use
// from a decoration inside a top-level function or generic also counts as a use of that top-level
// instruction (its users are followed too), because analyses such as the side-effect query read
// the decorations of callees and of their associated functions. `visited` and `workList` are
// caller-owned scratch storage.
static void markAffectedCodeDirty(
    IRInst* value,
    HashSet<IRInst*>& dirtyFuncs,
    HashSet<IRInst*>& visited,
    List<IRInst*>& workList)
{
    auto getTopLevel = [](IRInst* inst)
    {
        while (inst->getParent() && inst->getParent()->getOp() != kIROp_ModuleInst)
            inst = inst->getParent();
        return inst;
    };

    workList.clear();
    auto add = [&](IRInst* inst)
    {
        if (visited.add(inst))
            workList.add(inst);
    };
    add(value);
    // The callers of a function in a generic reference the generic, through a `specialize`.
    if (auto generic = findOuterGeneric(value))
        add(generic);
    for (Index i = 0; i < workList.getCount(); i++)
    {
        auto inst = workList[i];
        auto topLevel = getTopLevel(inst);
        if (as<IRGlobalValueWithCode>(topLevel))
            dirtyFuncs.add(topLevel);
        for (auto use = inst->firstUse; use; use = use->nextUse)
        {
            auto user = use->getUser();
            auto userTopLevel = getTopLevel(user);
            if (!as<IRGlobalValueWithCode>(userTopLevel))
            {
                add(userTopLevel);
                continue;
            }
            dirtyFuncs.add(userTopLevel);
            for (auto p = user; p != userTopLevel; p = p->getParent())
            {
                if (as<IRDecoration>(p))
                {
                    add(userTopLevel);
                    break;
                }
            }
        }
    }
}

// Splitting struct vars lets a field stored before a branch be known after it, so dead code that
// tests such a field is removed. It is limited to WGSL for now: a resource used only in that dead
// code stays bound in WGSL, and an application that binds what DXC's output uses (Unity's
// WebGPU backend) then has an unset binding. On other targets it only changes the emitted code.
static bool shouldSplitStructVars(TargetProgram* targetProgram, bool minimalOptimization)
{
    return !minimalOptimization && targetProgram &&
           isWGPUTarget(targetProgram->getTargetReq());
}

IRSimplificationOptions IRSimplificationOptions::getDefault(TargetProgram* targetProgram)
{
    IRSimplificationOptions result;
    result.minimalOptimization =
        targetProgram ? targetProgram->getOptionSet().shouldPerformMinimumOptimizations() : false;
    if (result.minimalOptimization)
        result.cfgOptions = CFGSimplificationOptions::getFast();
    else
        result.cfgOptions = CFGSimplificationOptions::getDefault();
    result.peepholeOptions = PeepholeOptimizationOptions();
    if (targetProgram)
        result.deadCodeElimOptions.keepGlobalParamsAlive =
            targetProgram->getOptionSet().getBoolOption(CompilerOptionName::PreserveParameters);
    result.deadCodeElimOptions.useFastAnalysis = result.minimalOptimization;
    result.splitStructVars = shouldSplitStructVars(targetProgram, result.minimalOptimization);
    return result;
}

IRSimplificationOptions IRSimplificationOptions::getFast(TargetProgram* targetProgram)
{
    IRSimplificationOptions result;
    result.minimalOptimization =
        targetProgram ? targetProgram->getOptionSet().shouldPerformMinimumOptimizations() : false;
    result.cfgOptions = CFGSimplificationOptions::getFast();
    result.peepholeOptions = PeepholeOptimizationOptions();
    if (targetProgram)
        result.deadCodeElimOptions.keepGlobalParamsAlive =
            targetProgram->getOptionSet().getBoolOption(CompilerOptionName::PreserveParameters);
    result.deadCodeElimOptions.useFastAnalysis = result.minimalOptimization;
    result.splitStructVars = shouldSplitStructVars(targetProgram, result.minimalOptimization);
    return result;
}

// Run a combination of SSA, SCCP, SimplifyCFG, and DeadCodeElimination pass
// until no more changes are possible.
void simplifyIR(
    IRModule* module,
    TargetProgram* target,
    IRSimplificationOptions options,
    DiagnosticSink* sink)
{
    SLANG_PROFILE;

    // Callee-side-effect memo shared by DCE and the removeRedundancyInFunc call below -- see
    // IRDeadCodeEliminationOptions::calleeSideEffectCache in slang-ir-dce.h for the authoritative
    // staleness contract. `propagateFuncProperties`, the only purity mutator this contract's
    // monotonicity invariant is about, runs once per outer iteration below, so clearing here
    // (before it runs) is a correctness requirement for that iteration. Unlike the sibling
    // simplifyNonSSAIR/simplifyFunc, this deliberately omits a second clear inside the inner
    // per-function loop (up to `kMaxFuncIterations` calls to `removeRedundancyInFunc` per
    // function, per outer iteration): safe because `propagateFuncProperties` already ran before
    // that inner loop starts, and nothing inside it mutates purity.
    Dictionary<IRInst*, bool> calleeSideEffectCache;
    if (!options.deadCodeElimOptions.calleeSideEffectCache)
        options.deadCodeElimOptions.calleeSideEffectCache = &calleeSideEffectCache;

    bool changed = true;
    const int kMaxIterations = 8;
    const int kMaxFuncIterations = 16;
    int iterationCounter = 0;

    // The per-function passes below are deterministic and run on each function until it stops
    // changing (or `kMaxFuncIterations` is reached). Besides the function body, they read only
    // callee decorations (`ReadNone`/`NoSideEffect`, written here only by
    // `propagateFuncProperties`) and module-level instructions. A function they left unchanged
    // would be left unchanged again, unless one of those inputs changed since. So after the first
    // iteration we only revisit the functions in `dirtyFuncs`:
    // - every function that changed in the previous iteration (it may not have converged, and its
    //   changes may affect functions processed before it);
    // - the users of a function whose side-effect properties changed, and of a generic whose
    //   unused parameters were removed (`markAffectedCodeDirty`).
    // Any other module-level change revisits every function. `removeRedundancy` also does, because
    // `tryRemoveRedundantStore` reads the uses of a global variable from other functions.
    // Termination is unchanged: `kMaxIterations` bounds the outer loop.
    HashSet<IRInst*> dirtyFuncs;
    HashSet<IRInst*> nextDirtyFuncs;
    List<IRFunc*> propertyChangedFuncs;
    List<IRInst*> changedValues;
    HashSet<IRInst*> markVisited;
    List<IRInst*> markWorkList;
    bool allDirty = true;

    // The functions that an earlier call simplified, with the same options, until they stopped
    // changing, and that no pass has changed since (`IRInst::m_changed`), would be left unchanged
    // again, for the reason given above: this call starts with the other functions, and with
    // what a changed function affects.
    UInt64 optionsKey = 1;
    {
        auto mix = [&](UInt64 v) { optionsKey = optionsKey * 0x9e3779b97f4a7c15ULL + v + 1; };
        mix(options.cfgOptions.removeTrivialSingleIterationLoops);
        mix(options.cfgOptions.removeSideEffectFreeLoops);
        mix(options.deadCodeElimOptions.keepExportsAlive);
        mix(options.deadCodeElimOptions.keepLayoutsAlive);
        mix(options.deadCodeElimOptions.useFastAnalysis);
        mix(options.deadCodeElimOptions.keepGlobalParamsAlive);
        mix(options.minimalOptimization);
        mix(options.removeRedundancy);
        mix(options.hoistLoopInvariantInsts);
        mix(options.splitStructVars);
        mix((UInt64)(size_t)target);
        const unsigned char* peepholeBytes = (const unsigned char*)&options.peepholeOptions;
        for (size_t i = 0; i < sizeof(options.peepholeOptions); i++)
            mix(peepholeBytes[i]);
        if (optionsKey == 0)
            optionsKey = 1;
    }
    if (module->m_simplifiedWithOptions == optionsKey && !module->m_globalsChanged &&
        !options.removeRedundancy)
    {
        allDirty = false;
        for (auto inst : module->getGlobalInsts())
        {
            if (inst->m_changed && as<IRGlobalValueWithCode>(inst))
                markAffectedCodeDirty(inst, dirtyFuncs, markVisited, markWorkList);
        }
    }
    module->m_simplifiedWithOptions = 0;

    while (changed && iterationCounter < kMaxIterations)
    {
        if (sink && sink->getErrorCount())
            break;

        changed = false;
        options.deadCodeElimOptions.calleeSideEffectCache->clear();

        propertyChangedFuncs.clear();
        changedValues.clear();
        bool globalChanged = false;
        globalChanged |= deduplicateGenericChildren(module);
        bool propertiesChanged = propagateFuncProperties(module, &propertyChangedFuncs);
        bool genericParamsChanged = removeUnusedGenericParam(module, &changedValues);
        globalChanged |=
            applySparseConditionalConstantPropagationForGlobalScope(module, target, sink);
        globalChanged |= peepholeOptimizeGlobalScope(target, module);
        globalChanged |= trimOptimizableTypes(module);
        changed |= globalChanged | propertiesChanged | genericParamsChanged;
        if (globalChanged || options.removeRedundancy)
            allDirty = true;
        if (!allDirty)
        {
            markVisited.clear();
            for (auto f : propertyChangedFuncs)
                markAffectedCodeDirty(f, dirtyFuncs, markVisited, markWorkList);
            for (auto v : changedValues)
                markAffectedCodeDirty(v, dirtyFuncs, markVisited, markWorkList);
        }
        nextDirtyFuncs.clear();
        for (auto inst : module->getGlobalInsts())
        {
            auto func = as<IRGlobalValueWithCode>(inst);
            if (!func)
                continue;
            if (!allDirty && !dirtyFuncs.contains(func))
                continue;
            bool funcChanged = true;
            bool funcEverChanged = false;
            int funcIterationCount = 0;
            while (funcChanged && funcIterationCount < kMaxFuncIterations)
            {
                // From the third round on, the previous round ended with dead-code elimination
                // and nothing has changed since (`constructSSA` only runs in the first round).
                if (funcIterationCount < 2)
                    eliminateDeadCode(func, options.deadCodeElimOptions);
                funcChanged = false;
                funcChanged |= applySparseConditionalConstantPropagation(func, target, sink);
                funcChanged |= peepholeOptimize(target, func);
                if (options.removeRedundancy)
                    funcChanged |= removeRedundancyInFunc(
                        func,
                        options.hoistLoopInvariantInsts,
                        options.deadCodeElimOptions.calleeSideEffectCache);
                funcChanged |= simplifyCFG(func, options.cfgOptions);
                // Note: we disregard the `changed` state from dead code elimination pass since
                // SCCP pass could be generating temporarily evaluated constant values and never
                // actually use them. DCE will always remove those nearly generated consts and
                // always returns true here. Run eliminate-dead-code twice to ensure optimizations
                // are applied on the dce'd code.
                //
                eliminateDeadCode(func, options.deadCodeElimOptions);
                if (funcIterationCount == 0)
                {
                    // Struct vars written one field at a time cannot be promoted whole; split
                    // them so that each field can be.
                    if (options.splitStructVars)
                        funcChanged |= splitStructVars(func);
                    funcChanged |= constructSSA(func);
                }
                changed |= funcChanged;
                funcEverChanged |= funcChanged;
                funcIterationCount++;
            }
            if (funcEverChanged)
                nextDirtyFuncs.add(func);
        }
        Swap(dirtyFuncs, nextDirtyFuncs);
        allDirty = false;
        iterationCounter++;
    }
    // Every function has stopped changing, unless the loop gave up. What the dead-code
    // elimination below changes is marked again.
    if (!changed && !(sink && sink->getErrorCount()))
    {
        for (auto inst : module->getGlobalInsts())
        {
            if (inst->m_changed)
                IRModule::clearChangeMarks(inst);
        }
        module->m_globalsChanged = false;
        module->m_simplifiedWithOptions = optionsKey;
    }
    eliminateDeadCode(module, options.deadCodeElimOptions);
}

void simplifyNonSSAIR(
    IRModule* module,
    TargetProgram* target,
    IRSimplificationOptions options,
    DiagnosticSink* sink)
{
    // Shared with removeRedundancy below, not just eliminateDeadCode -- see
    // IRDeadCodeEliminationOptions::calleeSideEffectCache in slang-ir-dce.h for the authoritative
    // staleness contract. Unlike simplifyIR, no step in this loop calls `propagateFuncProperties`
    // or otherwise mutates callee purity, so the per-iteration `clear()` below is NOT a
    // correctness requirement -- it is a deliberate, defensive choice mirroring simplifyIR's
    // clear for symmetry, at the cost of discarding cross-iteration cache reuse (including a
    // caller-supplied cache's entries, if one was passed in via `options`) every iteration.
    Dictionary<IRInst*, bool> calleeSideEffectCache;
    if (!options.deadCodeElimOptions.calleeSideEffectCache)
        options.deadCodeElimOptions.calleeSideEffectCache = &calleeSideEffectCache;

    bool changed = true;
    const int kMaxIterations = 8;
    int iterationCounter = 0;

    while (changed && iterationCounter < kMaxIterations)
    {
        changed = false;
        options.deadCodeElimOptions.calleeSideEffectCache->clear();
        changed |= applySparseConditionalConstantPropagationForGlobalScope(module, target, sink);
        changed |= peepholeOptimize(target, module, options.peepholeOptions);

        if (!options.minimalOptimization)
            changed |= removeRedundancy(
                module,
                options.hoistLoopInvariantInsts,
                options.deadCodeElimOptions.calleeSideEffectCache);
        changed |= simplifyCFG(module, options.cfgOptions);

        // Note: we disregard the `changed` state from dead code elimination pass since
        // SCCP pass could be generating temporarily evaluated constant values and never actually
        // use them. DCE will always remove those nearly generated consts and always returns true
        // here.
        eliminateDeadCode(module, options.deadCodeElimOptions);
        iterationCounter++;
    }
}


void simplifyFunc(
    TargetProgram* target,
    IRGlobalValueWithCode* func,
    IRSimplificationOptions options,
    DiagnosticSink* sink)
{
    // Same situation as simplifyNonSSAIR above: shared with removeRedundancyInFunc below, and
    // cleared every iteration as a defensive choice, not a correctness requirement -- see that
    // function's comment and IRDeadCodeEliminationOptions::calleeSideEffectCache in
    // slang-ir-dce.h.
    Dictionary<IRInst*, bool> calleeSideEffectCache;
    if (!options.deadCodeElimOptions.calleeSideEffectCache)
        options.deadCodeElimOptions.calleeSideEffectCache = &calleeSideEffectCache;

    bool changed = true;
    const int kMaxIterations = 8;
    int iterationCounter = 0;
    while (changed && iterationCounter < kMaxIterations)
    {
        if (sink && sink->getErrorCount())
            break;

        changed = false;
        options.deadCodeElimOptions.calleeSideEffectCache->clear();
        changed |= applySparseConditionalConstantPropagation(func, target, sink);
        changed |= peepholeOptimize(target, func);
        if (!options.minimalOptimization)
            changed |= removeRedundancyInFunc(
                func,
                options.hoistLoopInvariantInsts,
                options.deadCodeElimOptions.calleeSideEffectCache);
        changed |= simplifyCFG(func, options.cfgOptions);

        // Note: we disregard the `changed` state from dead code elimination pass since
        // SCCP pass could be generating temporarily evaluated constant values and never actually
        // use them. DCE will always remove those nearly generated consts and always returns true
        // here.
        eliminateDeadCode(func, options.deadCodeElimOptions);

        if (options.splitStructVars)
            changed |= splitStructVars(func);
        changed |= constructSSA(func);

        iterationCounter++;
    }
}
} // namespace Slang
