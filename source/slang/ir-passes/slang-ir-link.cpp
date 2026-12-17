// slang-ir-link.cpp
#include "slang-ir-link.h"

#include "compiler-core/slang-artifact.h"
#include "core/slang-performance-profiler.h"
#include "slang-ir-autodiff.h"
#include "slang-ir-specialize-target-switch.h"
#include "slang-ir-specialize.h"
#include "slang-ir-string-hash.h"
#include "slang-ir-translate.h"
#include "slang-legalize-types.h"
#include "slang/ir/slang-ir-insts.h"
#include "slang/ir/slang-ir-layout.h"
#include "slang/ir/slang-ir.h"
#include "slang/slang-capability.h"
#include "slang/slang-mangle.h"
#include "slang/slang-module-library.h"
#include "slang/slang-rich-diagnostics.h"


namespace Slang
{

/// Find a suitable layout for `entryPoint` in `programLayout`.
///
/// TODO: This function should be eliminated. See its body
/// for an explanation of the problems.
EntryPointLayout* findEntryPointLayout(ProgramLayout* programLayout, EntryPoint* entryPoint);

struct IRSpecSymbol : RefObject
{
    IRInst* irGlobalValue;
    RefPtr<IRSpecSymbol> nextWithSameName;

    // Set on the first symbol of a list that a `LibrarySymbolTable` keeps for later links: the
    // declaration `cloneGlobalValueWithLinkage` picks for the table's target, once known.
    bool isLibrarySymbolList = false;
    IRInst* bestForTarget = nullptr;
};

struct LibrarySymbolTable;

struct IRSpecEnv
{
    IRSpecEnv* parent = nullptr;

    // A map from original values to their cloned equivalents.
    typedef Dictionary<IRInst*, IRInst*> ClonedValueDictionary;
    ClonedValueDictionary clonedValues;
};

struct IRSharedSpecContext
{
    // The API-level target request
    TargetRequest* targetReq = nullptr;

    // The specialized module we are building
    RefPtr<IRModule> module;

    // A map from mangled symbol names to zero or
    // more global IR values that have that name,
    // in the *original* module.
    typedef Dictionary<ImmutableHashedString, RefPtr<IRSpecSymbol>> SymbolDictionary;
    SymbolDictionary symbols;

    Dictionary<ImmutableHashedString, bool> isImportedSymbol;

    bool useAutodiff = false;

    // True only for the final per-target code-generation link (`linkIR`). It is
    // false for `prelinkIR`, which pulls imported definitions into a module that
    // stays live past the link (and may be serialized, e.g. the core module) and
    // must therefore remain complete and self-consistent.
    bool isFinalCodegenLink = false;

    // Returns true when auto-diff link artifacts — module-scope `IRAnnotation`s
    // and the entries of differentiable-interface witness tables — may be left
    // out of the linked module.
    //
    // A program that does not use auto-diff never reads those artifacts, so
    // linking them in only bloats the module: each differentiable builtin the
    // program references (e.g. `sin`) drags its derivative functions and
    // `float`'s differential machinery through every downstream pass
    // (specialize / simplifyIR / DCE) before DCE finally removes them — the
    // compile-time regression introduced by PR #9808 (issue #11781). Pruning is
    // only safe in the final code-generation link, whose output is a throw-away
    // per-target copy: deferred witness-table entries are cloned on demand when
    // referenced by mangled name, and anything unused is removed by later DCE.
    // `prelinkIR` must never prune, because its output stays live and must
    // remain complete (see `isFinalCodegenLink` above).
    bool canPruneAutodiffLinkArtifacts() { return isFinalCodegenLink && !useAutodiff; }

    IRBuilder builderStorage;

    // The "global" specialization environment.
    IRSpecEnv globalEnv;

    // Diagnostic sink for reporting errors during linking.
    DiagnosticSink* sink = nullptr;

    // Set for a final code-generation link: the symbols of the library modules, kept by the
    // session for the links of other programs, and for each module that `findSymbols` searches,
    // its index in that table's modules (-1 for a module of the program itself).
    LibrarySymbolTable* librarySymbols = nullptr;
    List<Index> librarySymbolModuleIndices;

    // The capabilities of the target, set once per link for `isBetterForTarget`.
    CapabilitySet targetCaps;
    bool hasTargetCaps = false;
};

void insertGlobalValueSymbol(IRSharedSpecContext* sharedContext, IRInst* gv);
static bool isFunctionDefinedOrImported(IRInst* inst);

struct WitnessTableCloneInfo : RefObject
{
    IRWitnessTable* clonedTable;
    IRWitnessTable* originalTable;
    Dictionary<UnownedStringSlice, IRWitnessTableEntry*> deferredEntries;
};

// A value of the link-time constant evaluation that the final code-generation link uses to
// leave out code that is dead for the program being linked (see `planLinkTimeBranches`):
// not known yet, a known integer, bool or floating-point constant, or not a link-time constant.
struct LinkTimeValue
{
    enum class Kind : uint8_t
    {
        Unknown,
        Constant,
        Varying,
    };
    Kind kind = Kind::Unknown;
    bool isFloat = false;
    IRIntegerValue value = 0;
    IRFloatingPointValue floatValue = 0;

    static LinkTimeValue constant(IRIntegerValue v)
    {
        LinkTimeValue result;
        result.kind = Kind::Constant;
        result.value = v;
        return result;
    }
    static LinkTimeValue constantFloat(IRFloatingPointValue v)
    {
        LinkTimeValue result;
        result.kind = Kind::Constant;
        result.isFloat = true;
        result.floatValue = v;
        return result;
    }
    static LinkTimeValue varying()
    {
        LinkTimeValue result;
        result.kind = Kind::Varying;
        return result;
    }
    bool isConstant() const { return kind == Kind::Constant; }
    bool isUnknown() const { return kind == Kind::Unknown; }
    // A constant usable as a branch condition.
    bool isIntConstant() const { return kind == Kind::Constant && !isFloat; }
    bool operator==(const LinkTimeValue& other) const
    {
        if (kind != other.kind)
            return false;
        if (kind != Kind::Constant)
            return true;
        return isFloat == other.isFloat &&
               (isFloat ? floatValue == other.floatValue : value == other.value);
    }
};

struct IRSpecContextBase
{
    IRSharedSpecContext* shared;

    // Link-time values of global constants and of calls to constant functions, by original
    // inst, and for a constant function the inlining round that folds it (see
    // `evalLinkTimeGlobal`).
    Dictionary<IRInst*, LinkTimeValue> linkTimeGlobalValues;
    Dictionary<IRInst*, int> linkTimeFuncLevels;
    // Values the walk over left-out code has visited (see `walkLeftOutInst`).
    HashSet<IRInst*> leftOutVisited;

    IRSharedSpecContext* getShared() { return shared; }

    IRModule* getModule() { return getShared()->module; }

    List<IRModule*> irModules;

    HashSet<UnownedStringSlice> deferredWitnessTableEntryKeys;
    HashSet<IRInst*> globalsWithClonedAnnotations;
    HashSet<AnnotationCacheKey> clonedAnnotationKeys;
    List<RefPtr<WitnessTableCloneInfo>> witnessTables;

    IRSpecSymbol* findSymbols(UnownedStringSlice mangledName)
    {
        ImmutableHashedString hashedName(mangledName);
        RefPtr<IRSpecSymbol> symbol;
        if (shared->symbols.tryGetValue(hashedName, symbol))
            return symbol;
        if (shared->librarySymbols)
        {
            symbol = findSymbolsUsingLibraryTable(hashedName);
            shared->symbols[hashedName] = symbol;
            return symbol;
        }
        for (auto m : irModules)
        {
            for (auto inst : m->findSymbolByMangledName(hashedName))
                insertGlobalValueSymbol(shared, inst);
        }
        if (shared->symbols.tryGetValue(hashedName, symbol))
            return symbol;
        shared->symbols[hashedName] = nullptr;
        return nullptr;
    }

    RefPtr<IRSpecSymbol> findSymbolsUsingLibraryTable(ImmutableHashedString const& hashedName);

    // The current specialization environment to use.
    IRSpecEnv* env = nullptr;
    IRSpecEnv* getEnv()
    {
        // TODO: need to actually establish environments on contexts we create.
        //
        // Or more realistically we need to change the whole approach
        // to specialization and cloning so that we don't try to share
        // logic between two very different cases.


        return env;
    }

    // The IR builder to use for creating nodes
    IRBuilder* builder;

    // A callback to be used when a value that is not registerd in `clonedValues`
    // is needed during cloning. This gives the subtype a chance to intercept
    // the operation and clone (or not) as needed.
    virtual IRInst* maybeCloneValue(IRInst* originalVal) { return originalVal; }
};

void registerClonedValue(IRSpecContextBase* context, IRInst* clonedValue, IRInst* originalValue)
{
    if (!originalValue)
        return;

    // TODO: now that things are scoped using environments, we
    // shouldn't be running into the cases where a value with
    // the same key already exists. This should be changed to
    // an `Add()` call.
    //
    context->getEnv()->clonedValues[originalValue] = clonedValue;

    switch (clonedValue->getOp())
    {
    case kIROp_LookupWitnessMethod:
        {
            // If `originalVal` represents a witness table entry key, add the key
            // to witnessTableEntryWorkList.
            //
            // Built-in requirement keys (`IRBuiltinRequirementKey`) are hoistable
            // and carry no linkage/mangled name; their witness-table entries are
            // cloned eagerly (see `cloneWitnessTableImpl`), so they must not enter
            // the mangled-name-keyed deferred bookkeeping (every such key would
            // otherwise collide on the empty mangled name).
            auto reqKey = as<IRLookupWitnessMethod>(clonedValue)->getRequirementKey();
            if (!as<IRBuiltinRequirementKey>(reqKey))
                context->deferredWitnessTableEntryKeys.add(getMangledName(reqKey));
        }
        break;
    }
}

// Information on values to use when registering a cloned value
struct IROriginalValuesForClone
{
    IRInst* originalVal = nullptr;
    IRSpecSymbol* sym = nullptr;

    IROriginalValuesForClone() {}

    IROriginalValuesForClone(IRInst* originalValue)
        : originalVal(originalValue)
    {
    }

    IROriginalValuesForClone(IRSpecSymbol* symbol)
        : sym(symbol)
    {
    }
};

void registerClonedValue(
    IRSpecContextBase* context,
    IRInst* clonedValue,
    IROriginalValuesForClone const& originalValues)
{
    registerClonedValue(context, clonedValue, originalValues.originalVal);
    for (auto s = originalValues.sym; s; s = s->nextWithSameName)
    {
        registerClonedValue(context, clonedValue, s->irGlobalValue);
    }
}

IRInst* cloneInst(
    IRSpecContextBase* context,
    IRBuilder* builder,
    IRInst* originalInst,
    IROriginalValuesForClone const& originalValues);

static void cloneAnnotations(IRSpecContextBase* context, IRInst* clonedInst, IRInst* originalInst)
{
    // `IRAnnotation`s exclusively carry auto-diff trait associations: a target's
    // derivative functions and differential type/zero/add/pair witnesses. Every
    // `AnnotationKind` is differentiability-related (see the note at its
    // definition in slang-type-system-shared.h), so when auto-diff link
    // artifacts may be pruned we can skip cloning annotations wholesale instead
    // of distinguishing kinds. This restores the pre-PR-#9808 behavior where
    // derivative info was never linked into non-differentiating programs (see
    // `canPruneAutodiffLinkArtifacts` for the full safety argument).
    //
    // If this static_assert fires, a new `AnnotationKind` was added: confirm it
    // is auto-diff-related and bump the count, or teach this gate to
    // distinguish kinds — otherwise the new annotations are silently dropped
    // from every non-differentiating program.
    static_assert(
        int(AnnotationKind::CountOf) == 16,
        "AnnotationKind changed: revisit cloneAnnotations' wholesale-skip gate");
    if (context->getShared()->canPruneAutodiffLinkArtifacts())
        return;

    // Local annotations will be cloned normally as part of cloning their parent function/generic
    // body. For module-scope annotations, we need to look them up since they won't get
    // automatically pulled in.

    if (!originalInst->getParent() || originalInst->getParent()->getOp() != kIROp_ModuleInst)
        return;

    if (!context->globalsWithClonedAnnotations.add(originalInst))
        return;

    auto annotations =
        originalInst->getModule()->_getLinkingInfo()->getAnnotationsForTarget(originalInst);
    // We clone at most one annotation per (cloned target, kind), because `tryLookupAnnotation`
    // assumes a single value per (target, kind) and `cloneGlobalValueImpl` unions the
    // annotations of several declarations of one symbol onto one clone.
    for (auto annotation : annotations)
    {
        AnnotationCacheKey key = {clonedInst, AnnotationKind(annotation->getConformanceID())};
        if (!context->clonedAnnotationKeys.add(key))
            continue;
        cloneInst(context, context->builder, annotation, annotation);
    }
}

IRInst* cloneInst(IRSpecContextBase* context, IRBuilder* builder, IRInst* originalInst)
{
    auto clonedInst = cloneInst(context, builder, originalInst, originalInst);
    cloneAnnotations(context, clonedInst, originalInst);

    return clonedInst;
}

/// Clone any decorations from `originalValue` onto `clonedValue`
void cloneDecorations(IRSpecContextBase* context, IRInst* clonedValue, IRInst* originalValue)
{
    // TODO: In many cases we might be able to use this as a general-purpose
    // place to do cloning of *all* the children of an instruction, and
    // not just its decorations. We should look to refactor this code
    // later.

    IRBuilder builderStorage = *context->builder;
    IRBuilder* builder = &builderStorage;
    builder->setInsertInto(clonedValue);


    SLANG_UNUSED(context);
    for (auto originalDecoration : originalValue->getDecorations())
    {
        cloneInst(context, builder, originalDecoration);
    }

    // We will also clone the location here, just because this is a convenient bottleneck
    clonedValue->sourceLoc = originalValue->sourceLoc;
}

/// Clone any decorations and children from `originalValue` onto `clonedValue`
void cloneDecorationsAndChildren(
    IRSpecContextBase* context,
    IRInst* clonedValue,
    IRInst* originalValue)
{
    IRBuilder builderStorage = *context->builder;
    IRBuilder* builder = &builderStorage;
    builder->setInsertInto(clonedValue);

    SLANG_UNUSED(context);
    for (auto originalItem : originalValue->getDecorationsAndChildren())
    {
        cloneInst(context, builder, originalItem);
    }

    // We will also clone the location here, just because this is a convenient bottleneck
    clonedValue->sourceLoc = originalValue->sourceLoc;
}

// We use an `IRSpecContext` for the case where we are cloning
// code from one or more input modules to create a "linked" output
// module. Along the way, we will resolve profile-specific functions
// to the best definition for a given target.
//
struct IRSpecContext : IRSpecContextBase
{
    // Override the "maybe clone" logic so that we always clone
    virtual IRInst* maybeCloneValue(IRInst* originalVal) override;
};


IRInst* cloneGlobalValue(IRSpecContext* context, IRInst* originalVal);

IRInst* cloneValue(IRSpecContextBase* context, IRInst* originalValue);

IRType* cloneType(IRSpecContextBase* context, IRType* originalType);

IRInst* IRSpecContext::maybeCloneValue(IRInst* originalValue)
{
    switch (originalValue->getOp())
    {
    case kIROp_StructType:
    case kIROp_ClassType:
    case kIROp_Func:
    case kIROp_Generic:
    case kIROp_GlobalVar:
    case kIROp_GlobalParam:
    case kIROp_GlobalConstant:
    case kIROp_StructKey:
    case kIROp_InterfaceRequirementEntry:
    case kIROp_GlobalGenericParam:
    case kIROp_WitnessTable:
    case kIROp_InterfaceType:
    case kIROp_EnumType:
    case kIROp_SymbolAlias:
        {
            auto clonedInst = cloneGlobalValue(this, originalValue);
            cloneAnnotations(this, clonedInst, originalValue);
            return clonedInst;
        }

    case kIROp_BoolLit:
        {
            IRConstant* c = (IRConstant*)originalValue;
            return builder->getBoolValue(c->value.intVal != 0);
        }
        break;


    case kIROp_IntLit:
        {
            IRConstant* c = (IRConstant*)originalValue;
            return builder->getIntValue(cloneType(this, c->getDataType()), c->value.intVal);
        }
        break;

    case kIROp_FloatLit:
        {
            IRConstant* c = (IRConstant*)originalValue;
            return builder->getFloatValue(cloneType(this, c->getDataType()), c->value.floatVal);
        }
        break;

    case kIROp_StringLit:
        {
            IRConstant* c = (IRConstant*)originalValue;
            return builder->getStringValue(c->getStringSlice());
        }
        break;

    case kIROp_PtrLit:
        {
            IRConstant* c = (IRConstant*)originalValue;
            SLANG_RELEASE_ASSERT(c->value.ptrVal == nullptr);
            return builder->getNullPtrValue(cloneType(this, c->getFullType()));
        }
        break;

    case kIROp_VoidLit:
        {
            return builder->getVoidValue();
        }
        break;
    default:
        {
            // In the default case, assume that we have some sort of "hoistable"
            // instruction that requires us to create a clone of it.

            UInt argCount = originalValue->getOperandCount();
            ShortList<IRInst*> newArgs;
            newArgs.setCount(argCount);
            for (UInt aa = 0; aa < argCount; ++aa)
            {
                IRInst* originalArg = originalValue->getOperand(aa);
                IRInst* clonedArg = cloneValue(this, originalArg);
                newArgs[aa] = clonedArg;
            }
            IRInst* clonedValue = builder->createIntrinsicInst(
                cloneType(this, originalValue->getFullType()),
                originalValue->getOp(),
                argCount,
                newArgs.getArrayView().getBuffer());
            registerClonedValue(this, clonedValue, originalValue);

            cloneDecorationsAndChildren(this, clonedValue, originalValue);
            addHoistableInst(builder, clonedValue);
            cloneAnnotations(this, clonedValue, originalValue);
            return clonedValue;
        }
        break;
    }
}

IRInst* cloneValue(IRSpecContextBase* context, IRInst* originalValue);

// Find a pre-existing cloned value, or return null if none is available.
IRInst* findClonedValue(IRSpecContextBase* context, IRInst* originalValue)
{
    IRInst* clonedValue = nullptr;
    for (auto env = context->getEnv(); env; env = env->parent)
    {
        if (env->clonedValues.tryGetValue(originalValue, clonedValue))
        {
            return clonedValue;
        }
    }

    return nullptr;
}

IRInst* cloneValue(IRSpecContextBase* context, IRInst* originalValue)
{
    if (!originalValue)
        return nullptr;

    if (IRInst* clonedValue = findClonedValue(context, originalValue))
        return clonedValue;

    return context->maybeCloneValue(originalValue);
}

IRType* cloneType(IRSpecContextBase* context, IRType* originalType)
{
    return (IRType*)cloneValue(context, originalType);
}

void cloneGlobalValueWithCodeCommon(
    IRSpecContextBase* context,
    IRGlobalValueWithCode* clonedValue,
    IRGlobalValueWithCode* originalValue,
    IROriginalValuesForClone const& originalValues);

IRRate* cloneRate(IRSpecContextBase* context, IRRate* rate)
{
    return (IRRate*)cloneType(context, rate);
}

void maybeSetClonedRate(
    IRSpecContextBase* context,
    IRBuilder* builder,
    IRInst* clonedValue,
    IRInst* originalValue)
{
    if (auto rate = originalValue->getRate())
    {
        clonedValue->setFullType(
            builder->getRateQualifiedType(cloneRate(context, rate), clonedValue->getFullType()));
    }
}

IRGlobalVar* cloneGlobalVarImpl(
    IRSpecContextBase* context,
    IRBuilder* builder,
    IRGlobalVar* originalVar,
    IROriginalValuesForClone const& originalValues)
{
    auto clonedVar =
        builder->createGlobalVar(cloneType(context, originalVar->getDataType()->getValueType()));

    maybeSetClonedRate(context, builder, clonedVar, originalVar);

    registerClonedValue(context, clonedVar, originalValues);

    // Clone any code in the body of the variable, since this
    // represents the initializer.
    cloneGlobalValueWithCodeCommon(context, clonedVar, originalVar, originalValues);

    return clonedVar;
}

/// Clone certain special decorations for `clonedInst` from its (potentially multiple) definitions.
///
/// In most cases, once we've decided on the "best" definition to use for an IR instruction,
/// we only want the linking process to use the decorations from the single best definition.
/// In some casses, though, the canonical best definition might not have all the information.
///
/// A concrete example is the `[bindExistentialsSlots(...)]` decorations for global shader
/// parameters and entry points. These decorations are only generated as part of the IR
/// associated with a specialization of a program, and not the original IR for the modules
/// of the program.
///
/// A specialization can also introduce capabilities through a concrete type argument, such as
/// `genericMain<NeedsSpirv16>()` where NeedsSpirv16 requires `_spirv_1_6`. The layout IR records
/// that selected requirement, so preserve its capability and execution-mode decorations when
/// choosing the source module's function body or specializing a generic body.
///
/// This function scans through all the `originalValues` that were considered for `clonedInst`,
/// and copies over any decorations that are allowed to come from a non-"best" definition.
/// For a given decoration opcode, only one such decoration will ever be copied, except that
/// capability requirements are merged by atom so distinct requirements are all preserved.
/// Nothing is copied if the instruction already has a matching decoration.
///
static void cloneExtraDecorationsFromInst(
    IRSpecContextBase* context,
    IRBuilder* builder,
    IRInst* clonedInst,
    IRInst* originalInst)
{
    for (auto decoration : originalInst->getDecorations())
    {
        switch (decoration->getOp())
        {
        default:
            break;
        case kIROp_RequireCapabilityAtomDecoration:
            {
                auto atom = cast<IRRequireCapabilityAtomDecoration>(decoration)->getAtom();
                bool alreadyPresent = false;
                for (auto existing : clonedInst->getDecorations())
                {
                    if (auto requirement = as<IRRequireCapabilityAtomDecoration>(existing);
                        requirement && requirement->getAtom() == atom)
                    {
                        alreadyPresent = true;
                        break;
                    }
                }
                if (!alreadyPresent)
                    cloneInst(context, builder, decoration);
                break;
            }
        case kIROp_HLSLExportDecoration:
        case kIROp_BindExistentialSlotsDecoration:
        case kIROp_LayoutDecoration:
        case kIROp_PublicDecoration:
        case kIROp_SequentialIDDecoration:
        case kIROp_IntrinsicOpDecoration:
        case kIROp_NonCopyableTypeDecoration:
        case kIROp_DynamicDispatchWitnessDecoration:
        case kIROp_Shader64BitIndexingDecoration:
            if (!clonedInst->findDecorationImpl(decoration->getOp()))
            {
                cloneInst(context, builder, decoration);
            }
            break;
        }
    }

    // We will also copy over source location information from the alternative
    // values, in case any of them has it available.
    //
    if (originalInst->sourceLoc.isValid() && !clonedInst->sourceLoc.isValid())
    {
        clonedInst->sourceLoc = originalInst->sourceLoc;
    }
}

static void cloneExtraDecorations(
    IRSpecContextBase* context,
    IRInst* clonedInst,
    IROriginalValuesForClone const& originalValues)
{
    IRBuilder builderStorage = *context->builder;
    IRBuilder* builder = &builderStorage;
    builder->setInsertInto(clonedInst);

    // If the `clonedInst` already has any non-decoration
    // children, then we want to insert before those,
    // to maintain the invariant that decorations always
    // precede non-decoration instructions in the list of
    // decorations and children.
    //
    if (auto firstChild = clonedInst->getFirstChild())
    {
        builder->setInsertBefore(firstChild);
    }

    for (auto sym = originalValues.sym; sym; sym = sym->nextWithSameName)
    {
        cloneExtraDecorationsFromInst(context, builder, clonedInst, sym->irGlobalValue);
    }
}

void cloneSimpleGlobalValueImpl(
    IRSpecContextBase* context,
    IRInst* originalInst,
    IROriginalValuesForClone const& originalValues,
    IRInst* clonedInst,
    bool registerValue = true)
{
    if (registerValue)
        registerClonedValue(context, clonedInst, originalValues);

    // Set up an IR builder for inserting into the inst
    IRBuilder builderStorage = *context->builder;
    IRBuilder* builder = &builderStorage;
    builder->setInsertInto(clonedInst);

    // Clone any children of the instruction
    for (auto child : originalInst->getDecorationsAndChildren())
    {
        cloneInst(context, builder, child);
    }

    // Also clone certain decorations if they appear on *any*
    // definition of the symbol (not necessarily the one
    // we picked as the primary/best).
    //
    cloneExtraDecorations(context, clonedInst, originalValues);
}

IRGlobalParam* cloneGlobalParamImpl(
    IRSpecContextBase* context,
    IRBuilder* builder,
    IRGlobalParam* originalVal,
    IROriginalValuesForClone const& originalValues)
{
    auto clonedVal = builder->createGlobalParam(cloneType(context, originalVal->getFullType()));
    cloneSimpleGlobalValueImpl(context, originalVal, originalValues, clonedVal);

    return clonedVal;
}

IRGlobalConstant* cloneGlobalConstantImpl(
    IRSpecContextBase* context,
    IRBuilder* builder,
    IRGlobalConstant* originalVal,
    IROriginalValuesForClone const& originalValues)
{
    auto oldBuilder = context->builder;
    context->builder = builder;
    auto clonedType = cloneType(context, originalVal->getFullType());
    IRGlobalConstant* clonedVal = nullptr;
    if (auto originalInitVal = originalVal->getValue())
    {
        auto clonedInitVal = cloneValue(context, originalInitVal);
        clonedVal = builder->emitGlobalConstant(clonedType, clonedInitVal);
    }
    else
    {
        clonedVal = builder->emitGlobalConstant(clonedType);
    }

    cloneSimpleGlobalValueImpl(context, originalVal, originalValues, clonedVal);
    context->builder = oldBuilder;
    return clonedVal;
}

IRGeneric* cloneGenericImpl(
    IRSpecContextBase* context,
    IRBuilder* builder,
    IRGeneric* originalVal,
    IROriginalValuesForClone const& originalValues)
{
    auto clonedVal = builder->emitGeneric();
    registerClonedValue(context, clonedVal, originalValues);

    // Clone any code in the body of the generic, since this
    // computes its result value.
    cloneGlobalValueWithCodeCommon(context, clonedVal, originalVal, originalValues);

    // We want to clone extra decorations on the
    // return value from other symbols as well.
    auto clonedInnerVal = findGenericReturnVal(clonedVal);
    for (auto originalSym = originalValues.sym; originalSym;
         originalSym = originalSym->nextWithSameName.get())
    {
        auto originalGeneric = as<IRGeneric>(originalSym->irGlobalValue);
        if (!originalGeneric)
            continue;
        auto originalInnerVal = findGenericReturnVal(originalGeneric);

        // Register all generic parameters before cloning the decorations.
        auto clonedParam = clonedVal->getFirstParam();
        auto originalParam = originalGeneric->getFirstParam();

        ShortList<KeyValuePair<IRInst*, IRInst*>> paramMapping;
        for (; clonedParam && originalParam;
             (clonedParam = as<IRParam, IRDynamicCastBehavior::NoUnwrap>(clonedParam->next)),
             (originalParam = as<IRParam, IRDynamicCastBehavior::NoUnwrap>(originalParam->next)))
        {
            paramMapping.add(KeyValuePair<IRInst*, IRInst*>(clonedParam, originalParam));
        }
        // Generic parameter list does not match, bail.
        if (clonedParam || originalParam)
            continue;
        for (const auto& [key, value] : paramMapping)
            registerClonedValue(context, key, value);

        IRBuilder builderStorage = *builder;
        IRBuilder* decorBuilder = &builderStorage;
        decorBuilder->setInsertInto(clonedInnerVal);
        if (auto firstChild = clonedInnerVal->getFirstChild())
        {
            decorBuilder->setInsertBefore(firstChild);
        }
        cloneExtraDecorationsFromInst(context, decorBuilder, clonedInnerVal, originalInnerVal);
    }
    return clonedVal;
}

IRStructKey* cloneStructKeyImpl(
    IRSpecContextBase* context,
    IRBuilder* builder,
    IRStructKey* originalVal,
    IROriginalValuesForClone const& originalValues)
{
    auto clonedVal = builder->createStructKey();
    cloneSimpleGlobalValueImpl(context, originalVal, originalValues, clonedVal);
    return clonedVal;
}

IRGlobalGenericParam* cloneGlobalGenericParamImpl(
    IRSpecContextBase* context,
    IRBuilder* builder,
    IRGlobalGenericParam* originalVal,
    IROriginalValuesForClone const& originalValues)
{
    auto clonedVal = builder->emitGlobalGenericParam(originalVal->getFullType());
    cloneSimpleGlobalValueImpl(context, originalVal, originalValues, clonedVal);
    return clonedVal;
}

bool shouldDeepCloneWitnessTable(IRSpecContextBase* context, IRWitnessTable* table)
{
    // A table that carries an explicit keep-alive marking (user `export`, COM
    // interface, dynamic-dispatch type conformance) must stay complete: its
    // entries can never be pulled in on demand by mangled-name reference, so
    // deferring them would drop them. This rule is checked first so that the
    // differentiable-interface gate below can never override it.
    for (auto decor : table->getDecorations())
    {
        switch (decor->getOp())
        {
        case kIROp_HLSLExportDecoration:
        case kIROp_KeepAliveDecoration:
            return true;
        }
    }

    auto conformanceType = getResolvedInstForDecorations(table->getConformanceType());
    for (auto decor : conformanceType->getDecorations())
    {
        switch (decor->getOp())
        {
        case kIROp_ComInterfaceDecoration:
            return true;
        case kIROp_KnownBuiltinDecoration:
            {
                // Witness tables for the differentiable builtin interfaces carry
                // the auto-diff machinery (`Differential`, `dzero`/`dadd`,
                // fwd/bwd derivative methods). Deep-cloning one drags the whole
                // derivative-function closure of its concrete type (e.g. every
                // derivative of `sin`/`cos`/`sqrt` for `float`) through every
                // downstream pass, even when the program never differentiates —
                // the compile-time regression from PR #9808 (issue #11781).
                // Defer their entries instead, whenever pruning is allowed (see
                // `canPruneAutodiffLinkArtifacts`). Note that deferral is not
                // total: entries keyed by an `IRBuiltinRequirementKey` (e.g.
                // `Differential`/`dzero`/`dadd`) have no mangled name to defer
                // on, so `cloneWitnessTableImpl` still clones them eagerly;
                // only the mangled-name-keyed entries (the fwd/bwd derivative
                // methods) are pruned.
                auto name = as<IRKnownBuiltinDecoration>(decor)->getName();
                if (isDifferentiableInterfaceBuiltin(name))
                    return !context->getShared()->canPruneAutodiffLinkArtifacts();
                break;
            }
        default:
            break;
        }
    }

    return false;
}

IRWitnessTable* cloneWitnessTableImpl(
    IRSpecContextBase* context,
    IRBuilder* builder,
    IRWitnessTable* originalTable,
    IROriginalValuesForClone const& originalValues,
    IRWitnessTable* dstTable = nullptr,
    bool registerValue = true)
{
    IRWitnessTable* clonedTable = dstTable;
    IRType* clonedBaseType = nullptr;
    if (!clonedTable)
    {
        clonedBaseType = cloneType(context, (IRType*)(originalTable->getConformanceType()));
        auto clonedSubType = cloneType(context, (IRType*)(originalTable->getConcreteType()));
        clonedTable = builder->createWitnessTable(clonedBaseType, clonedSubType);
        if (clonedTable->hasDecorationOrChild())
            return clonedTable;
    }
    else
    {
        clonedBaseType = (IRType*)clonedTable->getConformanceType();
    }
    if (registerValue)
        registerClonedValue(context, clonedTable, originalValues);

    // Set up an IR builder for inserting into the witness table
    IRBuilder builderStorage = *context->builder;
    IRBuilder* entryBuilder = &builderStorage;
    entryBuilder->setInsertInto(clonedTable);

    // Clone decorations first
    for (auto decoration : originalTable->getDecorations())
    {
        cloneInst(context, entryBuilder, decoration);
    }
    cloneExtraDecorations(context, clonedTable, originalValues);

    RefPtr<WitnessTableCloneInfo> witnessInfo = new WitnessTableCloneInfo();
    witnessInfo->clonedTable = clonedTable;
    witnessInfo->originalTable = originalTable;

    bool shouldDeepClone = shouldDeepCloneWitnessTable(context, originalTable);

    // Clone only the witness table entries that are actually used
    for (auto child : originalTable->getDecorationsAndChildren())
    {
        if (auto entry = as<IRWitnessTableEntry>(child))
        {
            // Built-in requirement keys are hoistable and have no mangled name,
            // so they cannot key the deferred-entry dictionary below (they would
            // all collide on the empty name). Such entries are few (the
            // `IDifferentiable` requirements), so clone them eagerly instead of
            // deferring.
            bool isBuiltinReqEntry =
                as<IRBuiltinRequirementKey>(entry->getRequirementKey()) != nullptr;
            if (!shouldDeepClone && !isBuiltinReqEntry)
            {
                // Skip witness table entries during the first pass,
                // and just add them to the deferred work list.
                witnessInfo->deferredEntries.add(getMangledName(entry->getRequirementKey()), entry);
                continue;
            }
        }
        // Clone any non-entry children as is
        cloneInst(context, entryBuilder, child);
    }
    context->witnessTables.add(witnessInfo);

    return clonedTable;
}

IRWitnessTable* cloneWitnessTableWithoutRegistering(
    IRSpecContextBase* context,
    IRBuilder* builder,
    IRWitnessTable* originalTable,
    IRWitnessTable* dstTable = nullptr)
{
    return cloneWitnessTableImpl(
        context,
        builder,
        originalTable,
        IROriginalValuesForClone(),
        dstTable,
        false);
}

IRStructType* cloneStructTypeImpl(
    IRSpecContextBase* context,
    IRBuilder* builder,
    IRStructType* originalStruct,
    IROriginalValuesForClone const& originalValues)
{
    auto clonedStruct = builder->createStructType();
    cloneSimpleGlobalValueImpl(context, originalStruct, originalValues, clonedStruct);
    return clonedStruct;
}

IREnumType* cloneEnumTypeImpl(
    IRSpecContextBase* context,
    IRBuilder* builder,
    IREnumType* originalEnum,
    IROriginalValuesForClone const& originalValues)
{
    auto clonedEnum =
        builder->createEnumType(cloneType(context, (IRType*)originalEnum->getOperand(0)));
    cloneSimpleGlobalValueImpl(context, originalEnum, originalValues, clonedEnum);
    return clonedEnum;
}


IRInterfaceType* cloneInterfaceTypeImpl(
    IRSpecContextBase* context,
    IRBuilder* builder,
    IRInterfaceType* originalInterface,
    IROriginalValuesForClone const& originalValues)
{
    auto clonedInterface =
        builder->createInterfaceType(originalInterface->getOperandCount(), nullptr);
    registerClonedValue(context, clonedInterface, originalValues);

    for (UInt i = 0; i < originalInterface->getOperandCount(); i++)
    {
        auto clonedKey = cloneValue(context, originalInterface->getOperand(i));
        clonedInterface->setOperand(i, clonedKey);
    }
    cloneSimpleGlobalValueImpl(context, originalInterface, originalValues, clonedInterface, false);
    return clonedInterface;
}

bool isBetterForTarget(IRSpecContext* context, IRInst* newVal, IRInst* oldVal);

// Collects the insts of `block` that only auto-diff annotations need: the local `IRAnnotation`s
// themselves, and side-effect-free insts whose every use is such an inst. Core-module generics
// such as `vector<T,N>.dzero` compute, in their generic block, the forward/backward
// differentiable witnesses of their requirements only to annotate them. Cloning those lookups
// registers the differentiable requirement keys for on-demand witness-table cloning, which pulls
// the derivative machinery of `float`/`half` into every program. When auto-diff link artifacts
// may be pruned (see `canPruneAutodiffLinkArtifacts`), local annotations are dropped like the
// module-scope ones, and so are the insts that only they use.
static void collectAnnotationOnlyInsts(IRBlock* block, HashSet<IRInst*>& outInsts)
{
    bool hasAnnotation = false;
    for (auto inst : block->getChildren())
    {
        if (inst->getOp() == kIROp_Annotation)
        {
            hasAnnotation = true;
            break;
        }
    }
    if (!hasAnnotation)
        return;

    // Users follow their operands within a block, so a reverse walk classifies the users first.
    for (auto inst = block->getLastChild(); inst; inst = inst->getPrevInst())
    {
        if (inst->getOp() == kIROp_Annotation)
        {
            outInsts.add(inst);
            continue;
        }
        if (as<IRParam>(inst) || as<IRTerminatorInst>(inst) || !inst->hasUses() ||
            inst->mightHaveSideEffects())
            continue;
        bool onlyAnnotationUses = true;
        for (auto use = inst->firstUse; use; use = use->nextUse)
        {
            if (!outInsts.contains(use->getUser()))
            {
                onlyAnnotationUses = false;
                break;
            }
        }
        if (onlyAnnotationUses)
            outInsts.add(inst);
    }
}

// The definition that linking selects for `originalVal`, as `cloneGlobalValueWithLinkage` does.
static IRInst* findLinkedDefinition(IRSpecContext* context, IRInst* originalVal)
{
    auto linkage = originalVal->findDecoration<IRLinkageDecoration>();
    if (!linkage)
        return originalVal;
    IRInst* bestVal = nullptr;
    for (IRSpecSymbol* ss = context->findSymbols(linkage->getMangledName()); ss;
         ss = ss->nextWithSameName)
    {
        if (isBetterForTarget(context, ss->irGlobalValue, bestVal))
            bestVal = ss->irGlobalValue;
    }
    return bestVal ? bestVal : originalVal;
}

static LinkTimeValue evalLinkTimeLiteral(IRInst* inst)
{
    if (auto boolLit = as<IRBoolLit>(inst))
        return LinkTimeValue::constant(boolLit->getValue() ? 1 : 0);
    if (auto intLit = as<IRIntLit>(inst))
        return LinkTimeValue::constant(intLit->getValue());
    if (auto floatLit = as<IRFloatLit>(inst))
        return LinkTimeValue::constantFloat(floatLit->getValue());
    return LinkTimeValue::varying();
}

static LinkTimeValue meetLinkTimeValues(LinkTimeValue a, LinkTimeValue b)
{
    if (a.isUnknown())
        return b;
    if (b.isUnknown() || a == b)
        return a;
    return LinkTimeValue::varying();
}

static LinkTimeValue evalLinkTimeGlobal(IRSpecContext* context, IRInst* originalVal, int* outLevel);

// Which blocks of an original function the final link clones, and which of its conditional
// terminators it replaces by a direct branch, because their condition is a link-time constant.
struct LinkTimeBranchPlan
{
    // Blocks reachable from the entry when constant conditions are followed.
    HashSet<IRBlock*> executed;
    // Executed blocks, and blocks that the cloned code names without branching to them (a
    // loop's break or continue block that no executed branch reaches). The latter are cloned
    // as a block holding only `unreachable`, as SCCP leaves them.
    HashSet<IRBlock*> referenced;
    // Conditional terminators with a constant condition, and the block they branch to.
    Dictionary<IRInst*, IRBlock*> foldedTerminators;
};

static IRBlock* findConstantSwitchTarget(IRSwitch* switchInst, IRIntegerValue value)
{
    for (UInt cc = 0; cc < switchInst->getCaseCount(); ++cc)
    {
        auto caseVal = as<IRIntLit>(switchInst->getCaseValue(cc));
        if (!caseVal)
            return nullptr;
        if (caseVal->getValue() == value)
            return switchInst->getCaseLabel(cc);
    }
    return switchInst->getDefaultLabel();
}

// A small sparse conditional constant propagation over one original function (`run`), or over
// the module-scope expression that initializes a global constant. Values are literals, link-time global
// constants, calls to constant functions, block parameters, and `not`, `and`, `or`,
// comparisons and `select` of those. It folds only what the pipeline folds later anyway:
// `replaceGlobalConstants` and SCCP fold the constants, the constant-function rounds in
// `linkAndOptimizeIR` inline the calls, and `foldConstantLogicalOps` folds `and`/`or` with
// one constant operand and `select` with a constant condition.
struct LinkTimeAnalysis
{
    IRSpecContext* context;
    // The function `run` analyses. Only the parameters of its blocks can be not yet known; any
    // other parameter (such as one of an enclosing generic) is varying.
    IRGlobalValueWithCode* func = nullptr;
    Dictionary<IRInst*, LinkTimeValue> paramValues;
    Dictionary<IRInst*, LinkTimeValue> memo;
    HashSet<IRBlock*> executed;
    HashSet<IRInst*> forcedVarying;
    // The highest inlining round among the constant functions whose calls were folded.
    int maxCalleeLevel = 0;

    LinkTimeAnalysis(IRSpecContext* inContext)
        : context(inContext)
    {
    }

    LinkTimeValue eval(IRInst* inst, int depth = 0)
    {
        switch (inst->getOp())
        {
        case kIROp_BoolLit:
        case kIROp_IntLit:
        case kIROp_FloatLit:
            return evalLinkTimeLiteral(inst);
        case kIROp_GlobalConstant:
            return evalLinkTimeGlobal(context, inst, nullptr);
        case kIROp_Param:
            if (!func || !inst->getParent() || inst->getParent()->getParent() != func)
                return LinkTimeValue::varying();
            if (auto found = paramValues.tryGetValue(inst))
                return *found;
            return LinkTimeValue();
        default:
            break;
        }
        if (depth > 16)
            return LinkTimeValue::varying();
        if (auto found = memo.tryGetValue(inst))
            return *found;
        LinkTimeValue result = LinkTimeValue::varying();
        switch (inst->getOp())
        {
        case kIROp_Call:
            {
                auto callee = as<IRCall>(inst)->getCallee();
                if (as<IRFunc>(callee) && callee->getParent() &&
                    callee->getParent()->getOp() == kIROp_ModuleInst)
                {
                    int level = 0;
                    result = evalLinkTimeGlobal(context, callee, &level);
                    if (result.isConstant() && level > maxCalleeLevel)
                        maxCalleeLevel = level;
                }
                break;
            }
        case kIROp_Not:
            {
                auto operand = eval(inst->getOperand(0), depth + 1);
                if (operand.isIntConstant())
                    result = LinkTimeValue::constant(operand.value ? 0 : 1);
                else if (operand.isUnknown())
                    result = operand;
                break;
            }
        case kIROp_And:
        case kIROp_Or:
        case kIROp_BitAnd:
        case kIROp_BitOr:
            {
                if (!as<IRBoolType>(inst->getDataType()) || inst->getOperandCount() != 2)
                    break;
                const bool isAnd = inst->getOp() == kIROp_And || inst->getOp() == kIROp_BitAnd;
                auto left = eval(inst->getOperand(0), depth + 1);
                auto right = eval(inst->getOperand(1), depth + 1);
                // `and(false, x)` is false and `or(true, x)` is true, whatever `x` is.
                const IRIntegerValue absorbing = isAnd ? 0 : 1;
                auto absorbs = [&](const LinkTimeValue& v)
                { return v.isIntConstant() && (v.value != 0) == (absorbing != 0); };
                if (absorbs(left) || absorbs(right))
                    result = LinkTimeValue::constant(absorbing);
                else if (left.isIntConstant() && right.isIntConstant())
                    result = LinkTimeValue::constant(1 - absorbing);
                else if (left.isUnknown() || right.isUnknown())
                    result = LinkTimeValue();
                break;
            }
        case kIROp_Eql:
        case kIROp_Neq:
        case kIROp_Less:
        case kIROp_Greater:
        case kIROp_Leq:
        case kIROp_Geq:
            {
                auto left = eval(inst->getOperand(0), depth + 1);
                auto right = eval(inst->getOperand(1), depth + 1);
                if (left.isConstant() && right.isConstant() && left.isFloat == right.isFloat &&
                    (left.isFloat || (left.value >= 0 && right.value >= 0)))
                {
                    // Compared directly, so that a NaN compares unequal and unordered.
                    auto compare = [&](auto a, auto b)
                    {
                        switch (inst->getOp())
                        {
                        case kIROp_Eql:
                            return a == b;
                        case kIROp_Neq:
                            return a != b;
                        case kIROp_Less:
                            return a < b;
                        case kIROp_Greater:
                            return a > b;
                        case kIROp_Leq:
                            return a <= b;
                        default:
                            return a >= b;
                        }
                    };
                    const bool truth = left.isFloat ? compare(left.floatValue, right.floatValue)
                                                    : compare(left.value, right.value);
                    result = LinkTimeValue::constant(truth ? 1 : 0);
                }
                else if (left.isUnknown() || right.isUnknown())
                    result = LinkTimeValue();
                break;
            }
        case kIROp_Select:
            {
                auto cond = eval(inst->getOperand(0), depth + 1);
                if (cond.isIntConstant())
                {
                    auto chosen = inst->getOperand(cond.value ? 1 : 2);
                    if (chosen->getDataType() && chosen->getDataType() == inst->getDataType())
                        result = eval(chosen, depth + 1);
                }
                else if (cond.isUnknown())
                    result = LinkTimeValue();
                break;
            }
        default:
            break;
        }
        memo[inst] = result;
        return result;
    }

    // The block a conditional terminator goes to when its condition is a constant.
    IRBlock* findConstantTarget(IRInst* terminator, LinkTimeValue& outCond)
    {
        if (auto condBranch = as<IRConditionalBranch>(terminator))
        {
            outCond = eval(condBranch->getCondition());
            if (outCond.isIntConstant())
                return outCond.value ? condBranch->getTrueBlock() : condBranch->getFalseBlock();
        }
        else if (auto switchInst = as<IRSwitch>(terminator))
        {
            outCond = eval(switchInst->getCondition());
            if (outCond.isIntConstant())
                return findConstantSwitchTarget(switchInst, outCond.value);
        }
        return nullptr;
    }

    // Finds the executed blocks of `func`, following only the taken side of a conditional
    // branch with a constant condition.
    void run(IRGlobalValueWithCode* inFunc)
    {
        func = inFunc;
        auto entry = func->getFirstBlock();
        for (auto param : entry->getParams())
            paramValues[param] = LinkTimeValue::varying();
        executed.add(entry);

        bool changed = true;
        auto flowTo = [&](IRBlock* target, IRUnconditionalBranch* branch)
        {
            if (executed.add(target))
                changed = true;
            UInt index = 0;
            for (auto param : target->getParams())
            {
                LinkTimeValue incoming = LinkTimeValue::varying();
                if (branch && index < branch->getArgCount())
                    incoming = eval(branch->getArg(index));
                index++;
                LinkTimeValue old;
                if (auto found = paramValues.tryGetValue(param))
                    old = *found;
                auto updated = meetLinkTimeValues(old, incoming);
                if (!(updated == old))
                {
                    paramValues[param] = updated;
                    changed = true;
                }
            }
        };
        for (;;)
        {
            while (changed)
            {
                changed = false;
                memo.clear();
                for (auto block : func->getBlocks())
                {
                    if (!executed.contains(block))
                        continue;
                    auto terminator = block->getTerminator();
                    if (!terminator)
                        continue;
                    if (auto branch = as<IRUnconditionalBranch>(terminator))
                    {
                        flowTo(branch->getTargetBlock(), branch);
                        continue;
                    }
                    if (as<IRConditionalBranch>(terminator) || as<IRSwitch>(terminator))
                    {
                        LinkTimeValue cond;
                        if (auto target = findConstantTarget(terminator, cond))
                        {
                            flowTo(target, nullptr);
                            continue;
                        }
                        // An unknown condition waits for its operands, unless the fixed point
                        // was reached without them (see below).
                        if (cond.isUnknown() && !forcedVarying.contains(terminator))
                            continue;
                    }
                    for (UInt i = 0; i < terminator->getOperandCount(); ++i)
                    {
                        if (auto target = as<IRBlock>(terminator->getOperand(i)))
                        {
                            // The merge block of an `ifElse` or the break block of a `switch`
                            // is only reached through the branches inside.
                            if (auto ifElse = as<IRIfElse>(terminator);
                                ifElse && target == ifElse->getAfterBlock() &&
                                target != ifElse->getTrueBlock() &&
                                target != ifElse->getFalseBlock())
                                continue;
                            if (auto switchInst = as<IRSwitch>(terminator);
                                switchInst && i == 1)
                                continue;
                            flowTo(target, nullptr);
                        }
                    }
                }
            }
            // A condition that is still unknown at the fixed point depends on values that
            // never became known; treat it as varying and propagate again.
            memo.clear();
            for (auto block : func->getBlocks())
            {
                if (!executed.contains(block))
                    continue;
                auto terminator = block->getTerminator();
                if (!as<IRConditionalBranch>(terminator) && !as<IRSwitch>(terminator))
                    continue;
                LinkTimeValue cond;
                if (!findConstantTarget(terminator, cond) && cond.isUnknown() &&
                    forcedVarying.add(terminator))
                    changed = true;
            }
            if (!changed)
                break;
        }
        memo.clear();
    }
};

// The link-time value of a global constant, or of a call to a function that returns a
// link-time constant. `outLevel` receives the constant-function inlining round that folds
// such a call: 1 for a function whose body is only `return <constant>` (the form of Unity's
// `KW_IsEnabled()` keyword switches), one more for each level of wrapper whose result is a
// constant once its callees are inlined. The test mirrors `markConstantFunctionsForceInline`
// and its rounds in `linkAndOptimizeIR`, so that nothing is folded here that the pipeline would
// keep.
static LinkTimeValue evalLinkTimeGlobal(IRSpecContext* context, IRInst* originalVal, int* outLevel)
{
    if (auto found = context->linkTimeGlobalValues.tryGetValue(originalVal))
    {
        if (outLevel)
        {
            auto foundLevel = context->linkTimeFuncLevels.tryGetValue(originalVal);
            *outLevel = foundLevel ? *foundLevel : 0;
        }
        return *found;
    }
    // Guards against cycles through global constants and recursive functions.
    context->linkTimeGlobalValues[originalVal] = LinkTimeValue::varying();

    // The pipeline has four rounds of constant-function inlining; stay below that.
    const int kMaxLevel = 3;
    LinkTimeValue result = LinkTimeValue::varying();
    int level = 0;
    auto def = findLinkedDefinition(context, originalVal);
    if (auto globalConstant = as<IRGlobalConstant>(def))
    {
        if (auto val = globalConstant->getValue())
        {
            LinkTimeAnalysis analysis(context);
            result = analysis.eval(val);
            if (analysis.maxCalleeLevel != 0)
                result = LinkTimeValue::varying();
        }
    }
    else if (auto func = as<IRFunc>(def); func && func->getFirstBlock())
    {
        // A [ForceInline] function (such as Unity's `[ForceInline] extern bool KW_IsEnabled()`)
        // is inlined by the pipeline whether or not the constant-function rounds mark it, so its
        // calls are folded as well.
        bool eligible = true;
        for (auto decor : func->getDecorations())
        {
            switch (decor->getOp())
            {
            case kIROp_EntryPointDecoration:
            case kIROp_TargetIntrinsicDecoration:
            case kIROp_NoInlineDecoration:
                eligible = false;
                break;
            default:
                break;
            }
        }
        if (eligible)
        {
            LinkTimeAnalysis analysis(context);
            analysis.run(func);
            LinkTimeValue returned;
            for (auto block : func->getBlocks())
            {
                if (!analysis.executed.contains(block) || !eligible)
                    continue;
                for (auto inst : block->getChildren())
                {
                    if (as<IRParam>(inst))
                        continue;
                    if (auto ret = as<IRReturn>(inst))
                    {
                        returned = meetLinkTimeValues(returned, analysis.eval(ret->getVal()));
                    }
                    else if (as<IRConditionalBranch>(inst) || as<IRSwitch>(inst))
                    {
                        LinkTimeValue cond;
                        if (!analysis.findConstantTarget(inst, cond))
                            eligible = false;
                    }
                    else if (inst->getOp() == kIROp_UnconditionalBranch)
                    {
                    }
                    else if (!analysis.eval(inst).isConstant())
                    {
                        // Anything else must fold away: a loop, a call that is not to a
                        // constant function, or any other non-constant inst keeps the body
                        // from becoming `return <constant>`.
                        eligible = false;
                    }
                    if (!eligible)
                        break;
                }
            }
            level = 1 + analysis.maxCalleeLevel;
            if (eligible && returned.isConstant() && level <= kMaxLevel)
                result = returned;
        }
    }
    context->linkTimeGlobalValues[originalVal] = result;
    if (result.isConstant() && level)
        context->linkTimeFuncLevels[originalVal] = level;
    if (outLevel)
        *outLevel = result.isConstant() ? level : 0;
    return result;
}

bool shouldDeepCloneWitnessTable(IRSpecContextBase* context, IRWitnessTable* table);
static void walkLeftOutValue(IRSpecContext* context, IRInst* value);

// Code that a constant branch leaves out of the link is still walked, in the order the clone
// would have visited it, to clone each global shader parameter it reaches at the point where
// cloning it would have. Every parameter of the program layout is linked anyway (the
// global-scope layout clone below references them all), but the order of the parameters in the
// linked module is the order in which they are first reached, and that order decides the order
// of resource declarations in the output (and with `-no-hlsl-binding`, the registers that dxc
// assigns). Nothing else is cloned.
//
// Only values that carry code can lead to a parameter, so types, keys, layouts and constants
// are not walked.
static void walkLeftOutInst(IRSpecContext* context, IRInst* inst)
{
    for (UInt i = 0; i < inst->getOperandCount(); ++i)
        walkLeftOutValue(context, inst->getOperand(i));
    // As `cloneWitnessTableImpl`, a witness table clones its decorations and the entries it
    // clones eagerly; the other entries are cloned (after every parameter) only if looked up.
    auto table = as<IRWitnessTable>(inst);
    const bool deep = table && shouldDeepCloneWitnessTable(context, table);
    for (auto child : inst->getDecorationsAndChildren())
    {
        auto entry = as<IRWitnessTableEntry>(child);
        if (table && entry && !deep && !as<IRBuiltinRequirementKey>(entry->getRequirementKey()))
            continue;
        walkLeftOutInst(context, child);
    }
}

static void walkLeftOutValue(IRSpecContext* context, IRInst* value)
{
    if (!value)
        return;
    auto parent = value->getParent();
    if (!parent || parent->getOp() != kIROp_ModuleInst)
        return;
    switch (value->getOp())
    {
    case kIROp_GlobalParam:
    case kIROp_Func:
    case kIROp_Generic:
    case kIROp_Specialize:
    case kIROp_WitnessTable:
    case kIROp_GlobalVar:
        break;
    default:
        return;
    }
    if (findClonedValue(context, value) || !context->leftOutVisited.add(value))
        return;
    if (as<IRGlobalParam>(value))
    {
        cloneValue(context, value);
        return;
    }
    IRInst* def = value;
    if (value->findDecoration<IRLinkageDecoration>())
    {
        def = findLinkedDefinition(context, value);
        if (def != value && (findClonedValue(context, def) || !context->leftOutVisited.add(def)))
            return;
    }
    walkLeftOutInst(context, def);
}

// Plans the blocks of `func` to clone in the final link. Returns false (clone everything) when
// no conditional terminator has a link-time constant condition.
static bool planLinkTimeBranches(IRSpecContext* context, IRFunc* func, LinkTimeBranchPlan& plan)
{
    auto entry = func->getFirstBlock();
    if (!entry || entry == func->getLastBlock())
        return false;
    bool hasConditional = false;
    for (auto block : func->getBlocks())
    {
        auto terminator = block->getTerminator();
        if (as<IRConditionalBranch>(terminator) || as<IRSwitch>(terminator))
        {
            hasConditional = true;
            break;
        }
    }
    if (!hasConditional)
        return false;

    LinkTimeAnalysis analysis(context);
    analysis.run(func);
    for (auto block : func->getBlocks())
    {
        if (!analysis.executed.contains(block))
            continue;
        auto terminator = block->getTerminator();
        LinkTimeValue cond;
        if (auto target = analysis.findConstantTarget(terminator, cond))
            plan.foldedTerminators[terminator] = target;
    }
    if (plan.foldedTerminators.getCount() == 0)
        return false;

    plan.executed = _Move(analysis.executed);
    for (auto block : func->getBlocks())
    {
        if (!plan.executed.contains(block))
            continue;
        plan.referenced.add(block);
        for (auto inst : block->getChildren())
        {
            if (plan.foldedTerminators.containsKey(inst))
                continue;
            for (UInt i = 0; i < inst->getOperandCount(); ++i)
            {
                if (auto target = as<IRBlock>(inst->getOperand(i)))
                    plan.referenced.add(target);
            }
        }
    }
    return true;
}

void cloneGlobalValueWithCodeCommon(
    IRSpecContextBase* context,
    IRGlobalValueWithCode* clonedValue,
    IRGlobalValueWithCode* originalValue,
    IROriginalValuesForClone const& originalValues)
{
    // Next we are going to clone the actual code.
    IRBuilder builderStorage = *context->builder;
    IRBuilder* builder = &builderStorage;
    builder->setInsertInto(clonedValue);

    cloneDecorations(context, clonedValue, originalValue);
    cloneExtraDecorations(context, clonedValue, originalValues);
    clonedValue->setFullType((IRType*)cloneValue(context, originalValue->getFullType()));

    // In the final code-generation link, a conditional branch on a link-time constant (such as
    // a keyword switch) clones only the side it takes, so the code, callees, parameters and
    // strings that only the other side uses are never linked into this program.
    LinkTimeBranchPlan plan;
    bool pruneBranches = false;
    if (context->getShared()->isFinalCodegenLink && originalValue->getOp() == kIROp_Func)
    {
        pruneBranches = planLinkTimeBranches(
            static_cast<IRSpecContext*>(context),
            cast<IRFunc>(originalValue),
            plan);
    }
    const bool pruneAnnotations = context->getShared()->canPruneAutodiffLinkArtifacts();

    // We will walk through the blocks of the function, and clone each of them.
    //
    // We need to create the cloned blocks first, and then walk through them,
    // because blocks might be forward referenced (this is not possible
    // for other cases of instructions).
    for (auto originalBlock = originalValue->getFirstBlock(); originalBlock;
         originalBlock = originalBlock->getNextBlock())
    {
        if (pruneBranches && !plan.referenced.contains(originalBlock))
            continue;
        IRBlock* clonedBlock = builder->createBlock();
        clonedValue->addBlock(clonedBlock);
        registerClonedValue(context, clonedBlock, originalBlock);

#if 0
        // We can go ahead and clone parameters here, while we are at it.
        builder->curBlock = clonedBlock;
        for (auto originalParam = originalBlock->getFirstParam();
            originalParam;
            originalParam = originalParam->getNextParam())
        {
            IRParam* clonedParam = builder->emitParam(
                context->maybeCloneType(
                    originalParam->getFullType()));
            cloneDecorations(context, clonedParam, originalParam);
            registerClonedValue(context, clonedParam, originalParam);
        }
#endif
    }

    // Okay, now we are in a good position to start cloning
    // the instructions inside the blocks.
    {
        IRBlock* cb = clonedValue->getFirstBlock();
        struct ParamCloneInfo
        {
            IRParam* originalParam;
            IRParam* clonedParam;
        };
        HashSet<IRInst*> annotationOnlyInsts;
        for (IRBlock* ob = originalValue->getFirstBlock(); ob; ob = ob->getNextBlock())
        {
            if (pruneBranches && !plan.executed.contains(ob))
            {
                for (auto oi : ob->getChildren())
                    walkLeftOutInst(static_cast<IRSpecContext*>(context), oi);
            }
            if (pruneBranches && !plan.referenced.contains(ob))
                continue;
            ShortList<ParamCloneInfo> paramCloneInfos;
            SLANG_ASSERT(cb);

            builder->setInsertInto(cb);
            if (pruneBranches && !plan.executed.contains(ob))
            {
                builder->emitUnreachable();
                cb = cb->getNextBlock();
                continue;
            }
            if (pruneAnnotations)
            {
                annotationOnlyInsts.clear();
                collectAnnotationOnlyInsts(ob, annotationOnlyInsts);
            }
            for (auto oi = ob->getFirstInst(); oi; oi = oi->getNextInst())
            {
                if (oi->getOp() == kIROp_Param)
                {
                    // Params may have forward references in its type and
                    // decorations, so we just create a placeholder for it
                    // in this first pass.
                    IRParam* clonedParam = builder->emitParam(nullptr);
                    registerClonedValue(context, clonedParam, oi);
                    paramCloneInfos.add({(IRParam*)oi, clonedParam});
                }
                else if (pruneAnnotations && annotationOnlyInsts.contains(oi))
                {
                    // Only auto-diff annotations need it (see `collectAnnotationOnlyInsts`).
                }
                else if (IRBlock** target =
                             pruneBranches ? plan.foldedTerminators.tryGetValue(oi) : nullptr)
                {
                    builder->emitBranch(as<IRBlock>(findClonedValue(context, *target)));
                }
                else
                {
                    cloneInst(context, builder, oi);
                }
            }
            // Clone the type and decorations of parameters after all instructs in the block
            // have been cloned.
            for (auto param : paramCloneInfos)
            {
                builder->setInsertInto(param.clonedParam);
                param.clonedParam->setFullType(
                    (IRType*)cloneValue(context, param.originalParam->getFullType()));
                cloneDecorations(context, param.clonedParam, param.originalParam);
            }
            cb = cb->getNextBlock();
        }
    }
}

void checkIRDuplicate(IRInst* inst, IRInst* moduleInst, UnownedStringSlice const& mangledName)
{
#ifdef _DEBUG
    for (auto child : moduleInst->getDecorationsAndChildren())
    {
        if (child == inst)
            continue;

        if (auto childLinkage = child->findDecoration<IRLinkageDecoration>())
        {
            if (mangledName == childLinkage->getMangledName())
            {
                SLANG_UNEXPECTED("duplicate global instruction");
            }
        }
    }
#else
    SLANG_UNREFERENCED_PARAMETER(inst);
    SLANG_UNREFERENCED_PARAMETER(moduleInst);
    SLANG_UNREFERENCED_PARAMETER(mangledName);
#endif
}

void cloneFunctionCommon(
    IRSpecContextBase* context,
    IRFunc* clonedFunc,
    IRFunc* originalFunc,
    IROriginalValuesForClone const& originalValues,
    bool checkDuplicate = true)
{
    // First clone all the simple properties.
    clonedFunc->setFullType(cloneType(context, originalFunc->getFullType()));

    cloneGlobalValueWithCodeCommon(context, clonedFunc, originalFunc, originalValues);

    // Shuffle the function to the end of the list, because
    // it needs to follow its dependencies.
    //
    // TODO: This isn't really a good requirement to place on the IR...
    clonedFunc->moveToEnd();

    if (checkDuplicate)
    {
        if (auto linkage = clonedFunc->findDecoration<IRLinkageDecoration>())
        {
            checkIRDuplicate(
                clonedFunc,
                context->getModule()->getModuleInst(),
                linkage->getMangledName());
        }
    }
}

// We will forward-declare the subroutine for eagerly specializing
// an IR-level generic to argument values, because `specializeIRForEntryPoint`
// needs to perform this operation even though it is logically part of
// the later generic specialization pass.
//
/// Copy layout information for an entry-point function to its parameters.
///
/// When layout information is initially attached to an IR entry point,
/// it may be attached to a declaration that would have no `IRParam`s
/// to represent the entry-point parameters.
///
/// After linking, we expect an entry point to have a full definition,
/// so it becomes possible to copy per-parameter layout information
/// from the entry-point layout down to the individual parameters,
/// which simplifies subsequent IR steps taht want to look for
/// per-parameter layout information.
///
/// TODO: This step should probably be hoisted out to be an independent
/// IR pass that runs after linking, rather than being folded into
/// the linking step.
///
static void maybeCopyLayoutInformationToParameters(IRFunc* func, IRBuilder* builder)
{
    auto layoutDecor = func->findDecoration<IRLayoutDecoration>();
    if (!layoutDecor)
        return;

    auto entryPointLayout = as<IREntryPointLayout>(layoutDecor->getLayout());
    if (!entryPointLayout)
        return;

    if (auto firstBlock = func->getFirstBlock())
    {
        auto paramsStructLayout = getScopeStructLayout(entryPointLayout);
        Index paramLayoutCount = paramsStructLayout->getFieldCount();
        Index paramCounter = 0;
        for (auto pp = firstBlock->getFirstParam(); pp; pp = pp->getNextParam())
        {
            Index paramIndex = paramCounter++;
            if (paramIndex < paramLayoutCount)
            {
                auto paramLayout = paramsStructLayout->getFieldLayout(paramIndex);

                auto offsetParamLayout = applyOffsetToVarLayout(
                    builder,
                    paramLayout,
                    entryPointLayout->getParamsLayout());

                builder->addLayoutDecoration(pp, offsetParamLayout);
            }
            else
            {
                SLANG_UNEXPECTED("too many parameters");
            }
        }
    }
}

IRFunc* specializeIRForEntryPoint(
    IRSpecContext* context,
    String const& mangledName,
    EntryPoint* entryPoint,
    UnownedStringSlice nameOverride)
{
    // We start by looking up the IR symbol that
    // matches the mangled name given to the
    // function we want to emit.
    //
    // Note: the function decl-ref may refer to
    // a specialization of a generic function,
    // so that the mangled name of the decl-ref is
    // not the same as the mangled name of the decl.
    //
    IRSpecSymbol* sym = context->findSymbols(mangledName.getUnownedSlice());
    if (!sym)
    {
        String hashedName = getHashedName(mangledName.getUnownedSlice());
        sym = context->findSymbols(hashedName.getUnownedSlice());
        if (!sym)
        {
            SLANG_UNEXPECTED("no matching IR symbol");
            return nullptr;
        }
    }

    // Note: it is possible that `sym` shows multiple
    // definitions, coming from different IR modules that
    // were input to the linking process. We don't have
    // to do anything special about that here, because
    // we can use *any* of the IR values as the starting
    // point for cloning, and `cloneGlobalValue` will
    // follow the linkage decoration and discover the
    // other values on its own.
    //
    auto originalVal = sym->irGlobalValue;

    // We will start by cloning the entry point reference
    // like any other global value.
    //
    auto clonedVal = cloneGlobalValue(context, originalVal);

    // In the case where the user is requesting a specialization
    // of a generic entry point, we have a bit of a problem.
    //
    // This function is expected to return an `IRFunc` and
    // subsequent passes expect to find, e.g., layout information
    // attached to the parameters of such a func.
    //
    // In the generic case, the `clonedValue` won't be an
    // `IRFunc`, but instead an `IRSpecialize`.
    //
    if (auto clonedSpec = as<IRSpecialize>(clonedVal))
    {
        // The Right Thing to do here is to perform some
        // amount of generic specialization, at least
        // until we get back an `IRFunc`.
        //
        // The dangerous thing is that the generic specialization
        // pass can, in principle, change the signature of
        // functions, so that attaching parameter layout
        // information *after* specialization might not work.
        //
        // The compromise we make here is to directly
        // invoke the logic for specializing a generic.
        //
        // In theory this isn't valid, because there is no
        // way we can register the specialized function we
        // create so that it would be re-used by other instantiations
        // with the same arguments (because we cannot be
        // sure the generic arguments are themselves fully specialized)
        //
        // In practice this isn't really a problem, because
        // we don't want to share the definition between
        // an entry point and an ordinary function anyway.
        //
        auto specializedClone = specializeGeneric(clonedSpec);

        // Specialization fails when the entry point is specialized with an interface type, as
        // `-specialize IFoo` does for `computeMain<T : IFoo>`, because there is then no witness
        // table for the constraint. We report that the way the specialization pass reports
        // other generics specialized with an existential type, and `linkAndOptimizeIR` stops
        // on the error.
        //
        if (!specializedClone)
        {
            if (auto sink = context->shared->sink)
            {
                sink->diagnose(Diagnostics::CannotSpecializeGenericWithExistential{
                    .generic = getText(entryPoint->getName()),
                    .location = entryPoint->getFuncDecl()->getNameLoc()});
            }
            return nullptr;
        }

        // One special case we need to be aware of is that there
        // might be decorations attached to the `specialize`
        // instruction, which we then want to copy over to the
        // result of specialization.
        //
        cloneExtraDecorations(context, specializedClone, IROriginalValuesForClone(sym));

        // Now we will move to considering the specialized instruction
        // instead of the unspecialized one for all further steps.
        //
        clonedVal = specializedClone;
    }

    auto clonedFunc = as<IRFunc>(clonedVal);
    if (!clonedFunc)
    {
        SLANG_UNEXPECTED("expected entry point to be a function");
        UNREACHABLE_RETURN(nullptr);
    }

    if (!clonedFunc->findDecorationImpl(kIROp_KeepAliveDecoration))
    {
        context->builder->addKeepAliveDecoration(clonedFunc);
    }

    // If an IREntryPointDecoration already exist in the function,
    // check if we need to update its name with nameOverride.
    // If the decoration doesn't exist, create it with the desired name.
    if (auto entryPointDecor = clonedFunc->findDecoration<IREntryPointDecoration>())
    {
        if (nameOverride.getLength())
        {
            IRInst* operands[] = {
                entryPointDecor->getProfileInst(),
                context->builder->getStringValue(nameOverride),
                entryPointDecor->getModuleName()};
            context->builder
                ->addDecoration(clonedFunc, IROp::kIROp_EntryPointDecoration, operands, 3);
            entryPointDecor->removeAndDeallocate();
        }
    }
    else
    {
        if (!nameOverride.getLength())
            nameOverride = getUnownedStringSliceText(entryPoint->getName());
        IRInst* operands[] = {
            context->builder->getIntValue(
                context->builder->getIntType(),
                entryPoint->getProfile().raw),
            context->builder->getStringValue(nameOverride),
            context->builder->getStringValue(
                UnownedStringSlice(entryPoint->getModule()->getName()))};
        context->builder->addDecoration(clonedFunc, IROp::kIROp_EntryPointDecoration, operands, 3);
    }

    // Make layout directly available on native entry-point parameters. A structural `invoke`
    // still takes its logical Input<Context> parameter, while its parameter layout is empty.
    // Its native adapter and corresponding layout have not been generated yet.
    if (!entryPoint->isStructuralRayTracingEntryPoint())
    {
        maybeCopyLayoutInformationToParameters(clonedFunc, context->builder);
    }

    return clonedFunc;
}

// Get a string form of the target so that we can
// use it to match against target-specialization modifiers
//
CapabilitySet const& getTargetCapabilities(IRSpecContext* context)
{
    // `TargetRequest::getTargetCaps` returns a copy, under a lock; make it once per link.
    auto shared = context->getShared();
    if (!shared->hasTargetCaps)
    {
        shared->targetCaps = shared->targetReq->getTargetCaps();
        shared->hasTargetCaps = true;
    }
    return shared->targetCaps;
}

/// Get the most appropriate ("best") capability requirements for `inVal` based on the
/// `targetCaps`.
static CapabilitySet _getBestSpecializationCaps(IRInst* inVal, CapabilitySet const& targetCaps)
{
    IRInst* val = getResolvedInstForDecorations(inVal);

    // If the instruction has no target-related decorations,
    // then it is implied to be an unspecialized, target-independent
    // declaration.
    //
    // Such a declaration amounts to an empty set of capabilities.
    //
    if (!val->findDecoration<IRTargetDecoration>())
        return CapabilitySet::makeEmpty();

    if (auto targetSpecificDecoration =
            findBestTargetDecoration<IRTargetSpecificDefinitionDecoration>(inVal, targetCaps))
    {
        return targetSpecificDecoration->getTargetCaps();
    }
    else
    {
        return CapabilitySet::makeInvalid();
    }
}

// Is `newVal` marked as being a better match for our
// chosen code-generation target?
//
// TODO: there is a missing step here where we need
// to check if things are even available in the first place...
bool isBetterForTarget(IRSpecContext* context, IRInst* newVal, IRInst* oldVal)
{
    // Anything is better than nothing..
    if (oldVal == nullptr)
    {
        return true;
    }

    if (!context->getShared()->targetReq)
        return false;

    // For right now every declaration might have zero or more
    // decorations, representing the capabilities for which it is specialized.
    // Each decorations has a `CapabilitySet` to represent what it requires of a target.
    //
    // We need to look at all the candidate declarations for a symbol
    // and pick the one that has the "most specialized" set of capabilities
    // for our chosen target.
    //
    // In principle, this should be as simple as:
    //
    // * Ignore all decorations with capability sets that aren't subsets
    //   of the capabilities of our target.
    //
    // * From the remaining decorations, pick the one that is a superset
    //   of all the others (and give an ambiguity error if there is
    //   no unique "best" option).
    //
    // In practice, the choice is complicated by the way that we currently
    // have the compiler automatically deduce dependencies on extensions
    // or other features that were not included as part of the target
    // description by the user.
    //
    // In order to preserve the ability to infer more specialized requirements
    // than what the target includes, we change the two steps slightly:
    //
    // * Ignore all decorations with capability sets that are *incompatible*
    //   with the capabilities of our target, such that they could never be
    //   used together.
    //
    // * From all the remaining decorations, pick the one that is "better"
    //   than all the others in that it is either a supserset of each other
    //   candidate, or for each feature that another candidate requires,
    //   it requires a "better" feature that covers the same ground.
    //
    // Note: This approach isn't really sound, so we are likely to have
    // to tweak it over time. Most notably, we probably need/want to
    // push back on the automatic inference of extensions/versions in
    // the compiler as much as possible.
    //
    CapabilitySet const& targetCaps = getTargetCapabilities(context);
    CapabilitySet newCaps = _getBestSpecializationCaps(newVal, targetCaps);
    CapabilitySet oldCaps = _getBestSpecializationCaps(oldVal, targetCaps);

    // If either value returned an invalid capability set, it implies
    // that it cannot be used on this target at all, and the other
    // value should be considered better by default.
    //
    // Note: if both of the candidate values we have are incompatible
    // with our target, then it doesn't matter which we favor.
    //
    if (newCaps.isInvalid())
        return false;
    if (oldCaps.isInvalid())
        return true;

    bool isEqual = false;
    bool isNewBetter = newCaps.isBetterForTarget(oldCaps, targetCaps, isEqual);
    if (!isEqual)
        return isNewBetter;

    // All preceding factors being equal, an `[export]` is better
    // than an `[import]`.
    //
    bool newIsExport = newVal->findDecoration<IRExportDecoration>() != nullptr;
    bool oldIsExport = oldVal->findDecoration<IRExportDecoration>() != nullptr;
    if (newIsExport != oldIsExport)
        return newIsExport;

    // All preceding factors being equal, a definition is
    // better than a declaration.
    auto newIsDef = isDefinition(newVal);
    auto oldIsDef = isDefinition(oldVal);
    if (newIsDef != oldIsDef)
        return newIsDef;

    return false;
}

IRFunc* cloneFuncImpl(
    IRSpecContextBase* context,
    IRBuilder* builder,
    IRFunc* originalFunc,
    IROriginalValuesForClone const& originalValues)
{
    auto clonedFunc = builder->createFunc();
    registerClonedValue(context, clonedFunc, originalValues);
    cloneFunctionCommon(context, clonedFunc, originalFunc, originalValues);
    return clonedFunc;
}

// Can an inst with `opcode` contain basic blocks as children?
bool canInstContainBasicBlocks(IROp opcode)
{
    switch (opcode)
    {
    case kIROp_Expand:
        return true;
    default:
        return false;
    }
}

IRInst* cloneInst(
    IRSpecContextBase* context,
    IRBuilder* builder,
    IRInst* originalInst,
    IROriginalValuesForClone const& originalValues)
{
#if SLANG_ENABLE_IR_BREAK_ALLOC
    _debugSetInstBeingCloned(originalInst->_debugUID);
    SLANG_DEFER(_debugResetInstBeingCloned());
#endif

    switch (originalInst->getOp())
    {
        // We need to special-case any instruction that is not
        // allocated like an ordinary `IRInst` with trailing args.
    case kIROp_IntLit:
    case kIROp_FloatLit:
    case kIROp_BoolLit:
    case kIROp_StringLit:
    case kIROp_BlobLit:
    case kIROp_PtrLit:
    case kIROp_VoidLit:
        return cloneValue(context, originalInst);

    case kIROp_Func:
        return cloneFuncImpl(context, builder, cast<IRFunc>(originalInst), originalValues);

    case kIROp_GlobalVar:
        return cloneGlobalVarImpl(
            context,
            builder,
            cast<IRGlobalVar>(originalInst),
            originalValues);

    case kIROp_GlobalParam:
        return cloneGlobalParamImpl(
            context,
            builder,
            cast<IRGlobalParam>(originalInst),
            originalValues);

    case kIROp_GlobalConstant:
        return cloneGlobalConstantImpl(
            context,
            builder,
            cast<IRGlobalConstant>(originalInst),
            originalValues);

    case kIROp_WitnessTable:
        return cloneWitnessTableImpl(
            context,
            builder,
            cast<IRWitnessTable>(originalInst),
            originalValues);

    case kIROp_StructType:
        return cloneStructTypeImpl(
            context,
            builder,
            cast<IRStructType>(originalInst),
            originalValues);

    case kIROp_EnumType:
        return cloneEnumTypeImpl(context, builder, cast<IREnumType>(originalInst), originalValues);

    case kIROp_InterfaceType:
        return cloneInterfaceTypeImpl(
            context,
            builder,
            cast<IRInterfaceType>(originalInst),
            originalValues);

    case kIROp_Generic:
        return cloneGenericImpl(context, builder, cast<IRGeneric>(originalInst), originalValues);

    case kIROp_StructKey:
        return cloneStructKeyImpl(
            context,
            builder,
            cast<IRStructKey>(originalInst),
            originalValues);

    case kIROp_GlobalGenericParam:
        return cloneGlobalGenericParamImpl(
            context,
            builder,
            cast<IRGlobalGenericParam>(originalInst),
            originalValues);
    case kIROp_SymbolAlias:
        // If we encounter a symbol alias, we want to clone
        // the value it refers to instead of the alias itself.
        return context->maybeCloneValue(cast<IRSymbolAlias>(originalInst)->getOperand(0));
    default:
        break;
    }

    // The common case is that we just need to construct a cloned
    // instruction with the right number of operands, intialize
    // it, and then add it to the sequence.
    UInt argCount = originalInst->getOperandCount();
    ShortList<IRInst*> newArgs;
    newArgs.setCount(argCount);
    auto oldBuilder = context->builder;
    context->builder = builder;
    for (UInt aa = 0; aa < argCount; ++aa)
    {
        IRInst* originalArg = originalInst->getOperand(aa);
        IRInst* clonedArg = cloneValue(context, originalArg);
        newArgs[aa] = clonedArg;
    }
    auto funcType = cloneType(context, originalInst->getFullType());
    context->builder = oldBuilder;
    IRInst* clonedInst = builder->createIntrinsicInst(
        funcType,
        originalInst->getOp(),
        argCount,
        newArgs.getArrayView().getBuffer());
    builder->addInst(clonedInst);
    registerClonedValue(context, clonedInst, originalValues);
    if (canInstContainBasicBlocks(clonedInst->getOp()))
        cloneGlobalValueWithCodeCommon(
            context,
            (IRGlobalValueWithCode*)clonedInst,
            (IRGlobalValueWithCode*)originalInst,
            originalValues);
    else
        cloneDecorationsAndChildren(context, clonedInst, originalInst);
    cloneExtraDecorations(context, clonedInst, originalValues);
    return clonedInst;
}

IRInst* cloneGlobalValueImpl(
    IRSpecContext* context,
    IRInst* originalInst,
    IROriginalValuesForClone const& originalValues)
{
    auto clonedValue =
        cloneInst(context, &context->shared->builderStorage, originalInst, originalValues);
    clonedValue->moveToEnd();

    // A linked symbol can have several same-mangled-name declarations across the input
    // modules (e.g. an importing module's `[import]` and the defining module's `[export]`),
    // which link collapses into this one inst. Any of them may carry module-scope auto-diff
    // trait annotations, since the module that differentiates a symbol records them on its
    // own declaration, which need not be the one selected as `originalInst`. We therefore
    // recover the annotations from every declaration, not just `originalInst`. The selected
    // declaration is cloned first and `cloneAnnotations` dedups per (cloned target, kind) with
    // every call keyed on `clonedValue`, so the selected declaration's annotations take
    // precedence and a sibling only supplies a kind it lacks. A declaration in the module we
    // are linking into is skipped: its annotations stay in place, and its linking info is not
    // prebuilt.
    cloneAnnotations(context, clonedValue, originalInst);
    for (auto s = originalValues.sym; s; s = s->nextWithSameName)
    {
        if (s->irGlobalValue->getModule() != context->getModule())
            cloneAnnotations(context, clonedValue, s->irGlobalValue);
    }
    return clonedValue;
}

/// Clone a global value, which has the given `originalLinkage`.
///
/// The `originalVal` is a known global IR value with that linkage, if one is available.
/// (It is okay for this parameter to be null).
///
IRInst* cloneGlobalValueWithLinkage(
    IRSpecContext* context,
    IRInst* originalVal,
    IRLinkageDecoration* originalLinkage)
{
    // If the global value being cloned is already in target module, don't clone
    // Why checking this?
    //   When specializing a generic function G (which is already in target module),
    //   where G calls a normal function F (which is already in target module),
    //   then when we are making a copy of G via cloneFuncCommom(), it will recursively clone F,
    //   however we don't want to make a duplicate of F in the target module.
    if (originalVal->getParent() == context->getModule()->getModuleInst())
        return originalVal;

    // Check if we've already cloned this value, for the case where
    // an original value has already been established.
    if (originalVal)
    {
        if (IRInst* clonedVal = findClonedValue(context, originalVal))
        {
            return clonedVal;
        }
    }

    if (!originalLinkage)
    {
        // If there is no mangled name, then we assume this is a local symbol,
        // and it can't possibly have multiple declarations.
        return cloneGlobalValueImpl(context, originalVal, IROriginalValuesForClone(originalVal));
    }

    //
    // We will scan through all of the available declarations
    // with the same mangled name as `originalVal` and try
    // to pick the "best" one for our target.

    auto mangledName = originalLinkage->getMangledName();
    IRSpecSymbol* sym = context->findSymbols(mangledName);
    if (!sym)
    {
        if (!originalVal)
            return nullptr;

        // This shouldn't happen!
        SLANG_UNEXPECTED("no matching values registered");
        UNREACHABLE_RETURN(cloneGlobalValueImpl(context, originalVal, IROriginalValuesForClone()));
    }

    // We will try to track the "best" declaration we can find.
    //
    // Generally, one declaration will be better than another if it is
    // more specialized for the chosen target. Otherwise, we simply favor
    // definitions over declarations.
    //
    IRInst* bestVal = nullptr;
    if (sym->isLibrarySymbolList && sym->bestForTarget)
    {
        // The same list of declarations, for the same target, in an earlier link.
        bestVal = sym->bestForTarget;
    }
    else
    {
        for (IRSpecSymbol* ss = sym; ss; ss = ss->nextWithSameName)
        {
            IRInst* newVal = ss->irGlobalValue;
            if (isBetterForTarget(context, newVal, bestVal))
                bestVal = newVal;
        }
        if (sym->isLibrarySymbolList)
            sym->bestForTarget = bestVal;
    }

    if (!bestVal)
    {
        return nullptr;
    }

    // Check that the best value we found is valid: if it's a function,
    // it should either have a body, be an intrinsic, or be imported.
    // This catches cases like extension methods declared without a body,
    // which are not valid (extensions cannot define new requirements).
    if (!isFunctionDefinedOrImported(bestVal))
    {
        if (auto sink = context->shared->sink)
        {
            sink->diagnose(Diagnostics::UnresolvedSymbol{
                .symbol = bestVal,
                .location = bestVal->sourceLoc,
            });

            // Emit notes for all available declarations of this symbol
            for (IRSpecSymbol* ss = sym; ss; ss = ss->nextWithSameName)
            {
                sink->diagnose(Diagnostics::SeeDeclarationOfIr{.inst = ss->irGlobalValue});
            }
        }
    }

    // Check if we've already cloned this value, for the case where
    // we didn't have an original value (just a name), but we've
    // now found a representative value.
    if (!originalVal)
    {
        if (IRInst* clonedVal = findClonedValue(context, bestVal))
        {
            return clonedVal;
        }
    }

    return cloneGlobalValueImpl(context, bestVal, IROriginalValuesForClone(sym));
}

// Clone a global value, where `originalVal` is one declaration/definition, but we might
// have to consider others, in order to find the "best" version of the symbol.
IRInst* cloneGlobalValue(IRSpecContext* context, IRInst* originalVal)
{
    // We are being asked to clone a particular global value, but in
    // the IR that comes out of the front-end there could still
    // be multiple, target-specific, declarations of any given
    // global value, all of which share the same mangled name.
    return cloneGlobalValueWithLinkage(
        context,
        originalVal,
        originalVal->findDecoration<IRLinkageDecoration>());
}

void insertGlobalValueSymbol(IRSharedSpecContext* sharedContext, IRInst* gv)
{
    auto linkage = gv->findDecoration<IRLinkageDecoration>();

    // Don't try to register a symbol for global values
    // that don't have linkage.
    //
    if (!linkage)
        return;

    auto mangledName = String(linkage->getMangledName());

    RefPtr<IRSpecSymbol> sym = new IRSpecSymbol();
    sym->irGlobalValue = gv;

    RefPtr<IRSpecSymbol> prev;
    if (sharedContext->symbols.tryGetValue(mangledName, prev))
    {
        sym->nextWithSameName = prev->nextWithSameName;
        prev->nextWithSameName = sym;
    }
    else
    {
        sharedContext->symbols.add(mangledName, sym);
    }

    if (as<IRImportDecoration>(linkage))
        sharedContext->isImportedSymbol.tryGetValueOrAdd(mangledName, true);
    else
        sharedContext->isImportedSymbol.set(mangledName, false);
}

void insertGlobalValueSymbols(IRSharedSpecContext* sharedContext, IRModule* originalModule)
{
    if (!originalModule)
        return;

    for (auto ii : originalModule->getGlobalInsts())
    {
        insertGlobalValueSymbol(sharedContext, ii);
    }
}

// Library symbol tables
// =====================
//
// For each mangled name it meets, a link builds the list of the declarations of that name in all
// the modules it searches (`findSymbols`), and picks the best of them for the target
// (`cloneGlobalValueWithLinkage`, `isBetterForTarget`). Most names are declared only in library
// modules, which all the programs of a session that import them share, and which do not change
// once built (the assumption `ModuleLinkingInfo` makes too). For such a name, the list and the
// choice are the same in every link that searches the same library modules in the same order for
// the same target, so a `LibrarySymbolTable`, kept by the session, makes them once. A name that
// is also declared in one of the program's own modules (the module with the entry point declares
// what it imports, a link module exports link-time definitions) gets a list made for the link,
// which merges the program's declarations with the table's in the order of the modules.

struct LibrarySymbolTable : RefObject
{
    // The library modules, in the order the links that use this table search them. Kept alive
    // so that the instructions in `entries` stay valid.
    List<RefPtr<IRModule>> modules;

    // The target that `IRSpecSymbol::bestForTarget` is for.
    TargetRequest* target = nullptr;
    CapabilitySet targetCaps;

    struct Entry
    {
        // The declarations of the name in `modules`, in module order, and each one's module.
        List<IRInst*> declarations;
        List<Index> moduleIndices;

        // The list `findSymbols` makes from `declarations` alone (null if there are none).
        RefPtr<IRSpecSymbol> symbols;
    };
    Dictionary<ImmutableHashedString, Entry> entries;

    // Held for the whole of a link that uses the table.
    std::mutex mutex;
};

// The list `insertGlobalValueSymbol` makes when given `declarations` in order: the first one,
// then the others from the last to the second.
static RefPtr<IRSpecSymbol> makeSymbolList(ArrayView<IRInst*> declarations)
{
    if (declarations.getCount() == 0)
        return nullptr;
    RefPtr<IRSpecSymbol> first = new IRSpecSymbol();
    first->irGlobalValue = declarations[0];
    for (Index i = 1; i < declarations.getCount(); ++i)
    {
        RefPtr<IRSpecSymbol> symbol = new IRSpecSymbol();
        symbol->irGlobalValue = declarations[i];
        symbol->nextWithSameName = first->nextWithSameName;
        first->nextWithSameName = symbol;
    }
    return first;
}

static LibrarySymbolTable::Entry* findLibrarySymbolEntry(
    LibrarySymbolTable* table,
    ImmutableHashedString const& name)
{
    if (auto entry = table->entries.tryGetValue(name))
        return entry;
    LibrarySymbolTable::Entry entry;
    for (Index i = 0; i < table->modules.getCount(); ++i)
    {
        for (auto inst : table->modules[i]->findSymbolByMangledName(name))
        {
            entry.declarations.add(inst);
            entry.moduleIndices.add(i);
        }
    }
    entry.symbols = makeSymbolList(entry.declarations.getArrayView());
    if (entry.symbols)
        entry.symbols->isLibrarySymbolList = true;
    table->entries[name] = _Move(entry);
    return table->entries.tryGetValue(name);
}

RefPtr<IRSpecSymbol> IRSpecContextBase::findSymbolsUsingLibraryTable(
    ImmutableHashedString const& hashedName)
{
    auto table = shared->librarySymbols;
    auto& moduleIndices = shared->librarySymbolModuleIndices;

    bool declaredByProgram = false;
    for (Index i = 0; i < irModules.getCount(); ++i)
    {
        if (moduleIndices[i] < 0 && irModules[i]->findSymbolByMangledName(hashedName).getCount())
        {
            declaredByProgram = true;
            break;
        }
    }
    auto entry = findLibrarySymbolEntry(table, hashedName);
    if (!declaredByProgram)
        return entry->symbols;

    List<IRInst*> declarations;
    Index next = 0;
    for (Index i = 0; i < irModules.getCount(); ++i)
    {
        if (moduleIndices[i] < 0)
        {
            for (auto inst : irModules[i]->findSymbolByMangledName(hashedName))
                declarations.add(inst);
            continue;
        }
        while (next < entry->declarations.getCount() &&
               entry->moduleIndices[next] == moduleIndices[i])
            declarations.add(entry->declarations[next++]);
    }
    return makeSymbolList(declarations.getArrayView());
}

static const Index kMaxLibrarySymbolTables = 8;

// Find (or make) the session's table for the library modules among `irModules` and the target of
// this link, and set up `sharedContext` to use it.
static LibrarySymbolTable* useLibrarySymbolTable(
    Linkage* linkage,
    IRSharedSpecContext* sharedContext,
    ComponentType* program,
    List<IRModule*> const& builtinModules,
    List<IRModule*> const& irModules)
{
    // Library modules: the builtin modules, and the modules the program's modules import. The
    // program's own modules (the one with the entry point, link modules, the layout module) differ
    // from program to program.
    HashSet<IRModule*> libraryModuleSet;
    for (auto builtinModule : builtinModules)
        libraryModuleSet.add(builtinModule);
    program->enumerateModules(
        [&](Module* module)
        {
            for (auto dependency : module->getModuleDependencyList())
            {
                if (dependency != module && dependency->getIRModule())
                    libraryModuleSet.add(dependency->getIRModule());
            }
        });

    List<IRModule*> libraryModules;
    auto& moduleIndices = sharedContext->librarySymbolModuleIndices;
    moduleIndices.clear();
    for (auto irModule : irModules)
    {
        if (libraryModuleSet.contains(irModule))
        {
            moduleIndices.add(libraryModules.getCount());
            libraryModules.add(irModule);
        }
        else
        {
            moduleIndices.add(-1);
        }
    }

    auto targetReq = sharedContext->targetReq;
    sharedContext->targetCaps = targetReq->getTargetCaps();
    sharedContext->hasTargetCaps = true;

    auto& tables = linkage->m_librarySymbolTables;
    for (Index t = 0; t < tables.getCount(); ++t)
    {
        auto table = static_cast<LibrarySymbolTable*>(tables[t].get());
        if (table->target != targetReq || table->modules.getCount() != libraryModules.getCount() ||
            !(table->targetCaps == sharedContext->targetCaps))
            continue;
        bool sameModules = true;
        for (Index i = 0; i < libraryModules.getCount(); ++i)
        {
            if (table->modules[i].get() != libraryModules[i])
            {
                sameModules = false;
                break;
            }
        }
        if (!sameModules)
            continue;
        // Most recently used last.
        RefPtr<RefObject> kept = tables[t];
        tables.removeAt(t);
        tables.add(kept);
        return table;
    }

    if (tables.getCount() >= kMaxLibrarySymbolTables)
        tables.removeAt(0);
    RefPtr<LibrarySymbolTable> table = new LibrarySymbolTable();
    for (auto libraryModule : libraryModules)
        table->modules.add(libraryModule);
    table->target = targetReq;
    table->targetCaps = sharedContext->targetCaps;
    tables.add(table);
    return table;
}

void initializeSharedSpecContext(
    IRSharedSpecContext* sharedContext,
    Session* session,
    IRModule* inModule,
    TargetRequest* targetReq)
{
    RefPtr<IRModule> module = inModule;
    if (!module)
    {
        module = IRModule::create(session);
    }

    // Literals are cloned into the linked module, so its literal precision must be set first.
    if (targetReq && targetReq->getOptionSet().getBoolOption(CompilerOptionName::MinPrecisionAs32Bit))
        module->setMinPrecisionAs32Bit(true);

    sharedContext->builderStorage = IRBuilder(module);

    sharedContext->module = module;
    sharedContext->targetReq = targetReq;
}

struct IRSpecializationState
{
    CodeGenTarget target;
    TargetRequest* targetReq;

    IRModule* irModule = nullptr;

    IRSharedSpecContext sharedContextStorage;
    IRSpecContext contextStorage;

    IRSpecEnv globalEnv;

    IRSharedSpecContext* getSharedContext() { return &sharedContextStorage; }
    IRSpecContext* getContext() { return &contextStorage; }

    IRSpecializationState() { contextStorage.env = &globalEnv; }

    ~IRSpecializationState()
    {
        contextStorage = IRSpecContext();
        sharedContextStorage = IRSharedSpecContext();
    }
};

static bool doesFuncHaveDefinition(IRFunc* func)
{
    if (func->getFirstBlock() != nullptr)
        return true;
    for (auto decor : func->getDecorations())
    {
        switch (decor->getOp())
        {
        case kIROp_IntrinsicOpDecoration:
        case kIROp_TargetIntrinsicDecoration:
            return true;
        default:
            continue;
        }
    }
    return false;
}

/// Check if a function (or generic containing a function) is properly defined or imported.
/// Returns true if the value is not a function, or if it has a definition, is an intrinsic,
/// or is marked as imported.
static bool isFunctionDefinedOrImported(IRInst* inst)
{
    IRFunc* func = nullptr;

    // Handle generic case - unwrap the generic to get the function
    if (auto generic = as<IRGeneric>(inst))
    {
        func = as<IRFunc>(findGenericReturnVal(generic));
    }
    else
    {
        func = as<IRFunc>(inst);
    }

    // Not a function, no check needed
    if (!func)
        return true;

    // Check if it has a function body
    if (func->getFirstBlock() != nullptr)
        return true;

    // Check for decorations that indicate the function has an external/special implementation
    for (auto decor : func->getDecorations())
    {
        switch (decor->getOp())
        {
        // Intrinsic decorations
        case kIROp_IntrinsicOpDecoration:
        case kIROp_TargetIntrinsicDecoration:
        case kIROp_SPIRVOpDecoration:
        // Explicitly external functions
        case kIROp_ExternCDecoration:
        case kIROp_ExternCppDecoration:
        case kIROp_UserExternDecoration:
            return true;
        default:
            continue;
        }
    }

    // Check for import decorations on the original inst (for generics)
    if (inst->findDecoration<IRImportDecoration>() || inst->findDecoration<IRDllImportDecoration>())
        return true;


    return false;
}

static bool doesWitnessTableHaveDefinition(IRWitnessTable* wt)
{
    auto interfaceType = as<IRInterfaceType>(wt->getConformanceType());
    if (!interfaceType)
        return true;
    auto interfaceRequirementCount = interfaceType->getRequirementCount();
    if (interfaceRequirementCount == 0)
        return true;
    for (auto entry : wt->getChildren())
    {
        if (as<IRWitnessTableEntry>(entry))
            return true;
    }
    return false;
}

static bool doesTargetAllowUnresolvedFuncSymbol(TargetRequest* req)
{
    switch (req->getTarget())
    {
    case CodeGenTarget::HLSL:
    case CodeGenTarget::Metal:
    case CodeGenTarget::MetalLib:
    case CodeGenTarget::MetalLibAssembly:
    case CodeGenTarget::WGSL:
    case CodeGenTarget::DXIL:
    case CodeGenTarget::DXILAssembly:
    case CodeGenTarget::HostCPPSource:
    case CodeGenTarget::PyTorchCppBinding:
    case CodeGenTarget::ShaderHostCallable:
    case CodeGenTarget::ShaderSharedLibrary:
    case CodeGenTarget::HostHostCallable:
    case CodeGenTarget::CPPSource:
    case CodeGenTarget::CPPHeader:
    case CodeGenTarget::CUDASource:
    case CodeGenTarget::CUDAHeader:
    case CodeGenTarget::SPIRV:
        if (req->getOptionSet().getBoolOption(CompilerOptionName::IncompleteLibrary))
            return true;
        return false;
    case CodeGenTarget::HostLLVMIR:
    case CodeGenTarget::ShaderLLVMIR:
    case CodeGenTarget::HostObjectCode:
    case CodeGenTarget::ShaderObjectCode:
        return true;
    default:
        return false;
    }
}

static void diagnoseUnresolvedSymbols(TargetRequest* req, DiagnosticSink* sink, IRModule* module)
{
    for (auto globalSym : module->getGlobalInsts())
    {
        if (globalSym->findDecoration<IRImportDecoration>())
        {
            for (;;)
            {
                if (auto constant = as<IRGlobalConstant>(globalSym))
                {
                    if (constant->getOperandCount() == 0)
                    {
                        sink->diagnose(Diagnostics::UnresolvedSymbol{
                            .symbol = globalSym,
                            .location = globalSym->sourceLoc,
                        });
                    }
                }
                else if (auto genericSym = as<IRGeneric>(globalSym))
                {
                    globalSym = findGenericReturnVal(genericSym);
                    continue;
                }
                else if (auto funcSym = as<IRFunc>(globalSym))
                {
                    if (!doesFuncHaveDefinition(funcSym) &&
                        !doesTargetAllowUnresolvedFuncSymbol(req))
                    {
                        sink->diagnose(Diagnostics::UnresolvedSymbol{
                            .symbol = globalSym,
                            .location = globalSym->sourceLoc,
                        });
                    }
                }
                else if (auto witnessSym = as<IRWitnessTable>(globalSym))
                {
                    if (!doesWitnessTableHaveDefinition(witnessSym))
                    {
                        sink->diagnose(Diagnostics::UnresolvedSymbol{
                            .symbol = witnessSym,
                            .location = globalSym->sourceLoc,
                        });
                        if (auto concreteType = witnessSym->getConcreteType())
                        {
                            sink->diagnose(Diagnostics::SeeDeclarationOfIr{.inst = concreteType});
                        }
                    }
                }
                break;
            }
        }
    }
}

void convertAtomicToStorageBuffer(
    IRSpecContext* context,
    Dictionary<int, List<IRInst*>>& bindingToInstMapUnsorted)
{
    // Atomic_uint definitions needs to become a storage buffer to follow
    // GL_EXT_vulkan_glsl_relaxed and to allow translation of atomic_uint into SPIRV

    IRBuilder builder = *context->builder;

    for (auto& bindingToInstList : bindingToInstMapUnsorted)
    {
        int64_t maxOffset = 0;
        for (auto& i : bindingToInstList.second)
        {
            int64_t currOffset =
                int64_t(i->findDecoration<IRGLSLOffsetDecoration>()->getOffset()->getValue());
            maxOffset = (maxOffset < currOffset) ? currOffset : maxOffset;
        }
        auto instToSwitch = *bindingToInstList.second.begin();
        builder.setInsertBefore(instToSwitch);

        auto elementType = builder.getArrayType(
            builder.getUIntType(),
            builder.getIntValue(builder.getUIntType(), (maxOffset / sizeof(uint32_t)) + 1));

        StringBuilder nameStruct;
        nameStruct << "atomic_uints";
        nameStruct << bindingToInstList.first;
        nameStruct << "_t";
        nameStruct << "_paramGroup";
        auto structType = builder.createStructType();
        builder.addNameHintDecoration(structType, nameStruct.produceString().getUnownedSlice());

        auto elementBufferKey = builder.createStructKey();
        builder.addNameHintDecoration(elementBufferKey, UnownedStringSlice("_data"));
        auto elementBufferType = elementType;
        auto _dataField =
            builder.createStructField(structType, elementBufferKey, elementBufferType);

        auto std430 = builder._createInst(
            sizeof(IRTypeLayoutRules),
            builder.getType(kIROp_Std430BufferLayoutType),
            kIROp_Std430BufferLayoutType);
        IRGLSLShaderStorageBufferType* storageBuffer;
        {
            IRInst* ops[] = {structType, std430};
            storageBuffer = builder.createGLSLShaderStorableBufferType(2, ops);
        }

        instToSwitch->setFullType(storageBuffer);

        // All references to a atomic_uint need to be an element ref. to emulate storage buffer
        // usage All function calls must be inlined since storage buffers cannot pass as
        // parameters to atomic methods
        for (auto& i : bindingToInstList.second)
        {
            int64_t currOffset =
                int64_t(i->findDecoration<IRGLSLOffsetDecoration>()->getOffset()->getValue());

            // we need a next node to be stored since the following code
            // changes IRUse* of the use->user node, meaning we will lose
            // our IRUse list of the atomic_uint being swapped out
            IRUse* next = nullptr;
            for (auto use = i->firstUse; use; use = next)
            {
                next = use->nextUse;
                auto user = use->user;

                switch (user->getOp())
                {
                case kIROp_StructFieldLayoutAttr:
                    {
                        // Definitions do nothing if unused
                        break;
                    }
                case kIROp_Call:
                    {
                        builder.setInsertBefore(user);
                        auto fieldAddress = builder.emitFieldAddress(
                            builder.getPtrType(_dataField->getFieldType()),
                            instToSwitch,
                            _dataField->getKey());
                        auto elementAddr = builder.emitElementAddress(
                            builder.getPtrType(builder.getUIntType()),
                            fieldAddress,
                            builder.getIntValue(builder.getIntType(), currOffset / 4));

                        user->setOperand(1, elementAddr);
                        auto funcTypeInst = (user->getOperand(0));
                        auto funcType = funcTypeInst->getFullType();

                        auto paramReplacment =
                            builder.getBorrowInOutParamType(builder.getUIntType());
                        funcType->getOperand(1)->replaceUsesWith(paramReplacment);
                        builder.addForceInlineDecoration(funcTypeInst);

                        break;
                    }
                }
            }
            if (i->typeUse.usedValue->getOp() == kIROp_GLSLAtomicUintType)
            {
                i->removeAndDeallocate();
            }
        }
    }
}

/// Replace directly-declared GLSL atomic-counter globals with storage-buffer-backed globals.
///
/// The GLSL front end lowers each supported `atomic_uint` global to a global whose direct type is
/// `kIROp_GLSLAtomicUintType` and whose layout carries its binding and byte offset. This pass
/// groups those globals by binding and rewrites their direct uses to the representation shared by
/// SPIR-V and HLSL emission. Aggregate types containing atomic counters are outside that existing
/// lowering contract and are intentionally not rediscovered by recursively walking arbitrary type
/// graphs. Source semantic checking rejects a direct global that lacks the required GLSL binding
/// layout; the release assertions below enforce that producer contract for loaded serialized IR.
static void replaceGLSLAtomicUintGlobals(IRSpecContext* context, IRModule* irModule)
{
    Dictionary<int, List<IRInst*>> bindingToInstMapUnsorted;
    for (auto inst : irModule->getGlobalInsts())
    {
        if (inst->typeUse.usedValue)
        {
            switch (inst->typeUse.usedValue->getOp())
            {
            case kIROp_GLSLAtomicUintType:
                {
                    // GLSL drivers can implement `atomic_uint` through
                    // `GL_EXT_vulkan_glsl_relaxed`, but the placeholder type cannot be emitted as
                    // SPIR-V or HLSL. Use the existing storage-buffer representation for both.
                    auto layoutDecoration = inst->findDecoration<IRLayoutDecoration>();
                    SLANG_RELEASE_ASSERT(layoutDecoration);
                    auto layout = layoutDecoration->getLayout();
                    SLANG_RELEASE_ASSERT(layout->getOperandCount() > 1);
                    auto layoutVal = as<IRVarOffsetAttr>(layout->getOperand(1));
                    SLANG_RELEASE_ASSERT(layoutVal);
                    bindingToInstMapUnsorted
                        .getOrAddValue(uint32_t(layoutVal->getOffset()), List<IRInst*>())
                        .add(inst);
                    break;
                }
            };
        }
    }

    convertAtomicToStorageBuffer(context, bindingToInstMapUnsorted);
}

bool isDiffPairType(IRInst* type)
{
    for (;;)
    {
        auto type1 = (IRType*)unwrapAttributedType(type);
        auto type2 = unwrapArray(type1);
        if (type2 == type)
            break;
        type = type2;
    }
    return as<IRDifferentialPairTypeBase>(type) != nullptr;
}

// Returns true if `inst` or any inst nested under it is an `IRTranslateBase`
// (`ForwardDifferentiate`, `BackwardDifferentiatePropagate`, ...) — the
// representation of a `fwd_diff`/`bwd_diff` request before auto-diff
// processing runs.
static bool containsTranslateInst(IRInst* inst)
{
    if (as<IRTranslateBase>(inst))
        return true;
    for (auto child : inst->getChildren())
    {
        if (containsTranslateInst(child))
            return true;
    }
    return false;
}

// Returns true if `module` requests any auto-diff translation, i.e. contains
// an `IRTranslateBase` inst anywhere in its inst tree.
//
// This detector gates auto-diff link-time pruning in the final codegen link
// (see `IRSharedSpecContext::canPruneAutodiffLinkArtifacts`), which makes its
// completeness load-bearing: a false negative does not just skip extra link
// work, it strips annotations and defers witness entries that auto-diff
// processing would later need. The scan is therefore a full recursive walk,
// not just a walk of module-scope insts: although `IRTranslateBase` is
// hoistable, translation requests routinely sit inside function and generic
// bodies rather than as direct module-scope insts (a request whose callee
// depends on a generic parameter cannot hoist past the generic that owns it,
// e.g. tests/autodiff/fwd-diff-nested-in-generic.slang). This is empirically
// load-bearing: replacing this walk with a module-scope-children-only scan
// fails ~240 tests under tests/autodiff/, including an ICE in DiffPair
// lowering on tests/autodiff/no-diff-interface-subscript.slang.
bool doesModuleUseAutodiff(IRModule* module)
{
    return containsTranslateInst(module->getModuleInst());
}

void cloneUsedWitnessTableEntries(IRSpecContext* context)
{
    bool changed = true;
    while (changed)
    {
        changed = false;
        for (Index i = 0; i < context->witnessTables.getCount(); i++)
        {
            auto table = context->witnessTables[i].get();
            ShortList<UnownedStringSlice> entriesToRemove;
            for (auto entry : table->deferredEntries)
            {
                if (context->deferredWitnessTableEntryKeys.contains(entry.first))
                {
                    IRBuilder builder(table->clonedTable);
                    builder.setInsertInto(table->clonedTable);
                    auto deferredKeyCount = context->deferredWitnessTableEntryKeys.getCount();
                    cloneInst(context, &builder, entry.second);
                    entriesToRemove.add(entry.first);
                    if (deferredKeyCount != context->deferredWitnessTableEntryKeys.getCount())
                        changed = true;
                }
            }
            for (auto entry : entriesToRemove)
            {
                table->deferredEntries.remove(entry);
            }
        }
    }
}

LinkedIR linkIR(CodeGenContext* codeGenContext)
{
    SLANG_PROFILE;

    // Once source modules have been lowered and linked, the IR is the complete definition of the
    // program. Back-end transformations must be selected from IR operations/decorations or from
    // target/code-generation options. An input source language, and especially a legacy front-end
    // option such as `-allow-glsl`, is not a valid back-end policy switch.

    auto linkage = codeGenContext->getLinkage();
    auto program = codeGenContext->getProgram();
    auto session = codeGenContext->getSession();
    auto target = codeGenContext->getTargetFormat();
    auto targetProgram = codeGenContext->getTargetProgram();
    auto targetReq = codeGenContext->getTargetReq();

    // TODO: We need to make sure that the program we are being asked
    // to compile has been "resolved" so that it has no outstanding
    // unsatisfied requirements.

    IRSpecializationState stateStorage;
    auto state = &stateStorage;

    state->target = target;
    state->targetReq = targetReq;
    auto& irModules = stateStorage.contextStorage.irModules;

    auto sharedContext = state->getSharedContext();
    initializeSharedSpecContext(sharedContext, session, nullptr, targetReq);
    sharedContext->sink = codeGenContext->getSink();

    state->irModule = sharedContext->module;

    // We need to be able to look up IR definitions for any symbols in
    // modules that the program depends on (transitively). To
    // accelerate lookup, we will create a symbol table for looking
    // up IR definitions by their mangled name.
    //
    auto globalSession = static_cast<Session*>(linkage->getGlobalSession());
    List<IRModule*> builtinModules;
    for (auto& m : globalSession->coreModules)
        builtinModules.add(m->getIRModule());

    // Link modules in the program.
    program->enumerateIRModules(
        [&](IRModule* module)
        {
            if (module->getName() == globalSession->glslModuleName)
                builtinModules.add(module);
            else
                irModules.add(module);
        });

    // We will also consider the IR global symbols from the IR module
    // attached to the `TargetProgram`, since this module is
    // responsible for associating layout information to those
    // global symbols via decorations.
    //
    auto irModuleForLayout = targetProgram->getExistingIRModuleForLayout();
    if (irModuleForLayout)
        irModules.add(irModuleForLayout);

    Index userModuleCount = irModules.getCount();
    irModules.addRange(builtinModules);
    ArrayView<IRModule*> userModules = irModules.getArrayView(0, userModuleCount);

    // Source/layout/builtin modules are fully built by this point. Build the module-owned linker
    // global acceleration cache once here so the linker can avoid repeated global scans and
    // high-fanout use-list walks.
    for (auto irModule : irModules)
        irModule->_ensureLinkingInfo();

    // Share the symbols of the library modules with the other links of this session.
    // Prototype switch: SLANG_LIBRARY_SYMBOL_TABLE=0 turns it off.
    std::unique_lock<std::mutex> librarySymbolTableLock;
    {
        const char* mode = getenv("SLANG_LIBRARY_SYMBOL_TABLE");
        if (targetReq && !(mode && strcmp(mode, "0") == 0))
        {
            auto table =
                useLibrarySymbolTable(linkage, sharedContext, program, builtinModules, irModules);
            librarySymbolTableLock = std::unique_lock<std::mutex>(table->mutex);
            sharedContext->librarySymbols = table;
        }
    }

    // This is the final per-target code-generation link, so auto-diff artifacts
    // the program never uses may be pruned (see
    // `IRSharedSpecContext::canPruneAutodiffLinkArtifacts`).
    sharedContext->isFinalCodegenLink = true;

    // Check if any user module uses auto-diff, if so we will need to link
    // additional witnesses and decorations.
    for (IRModule* irModule : userModules)
    {
        if (sharedContext->useAutodiff)
            break;
        sharedContext->useAutodiff = irModule->_getOrCreateLinkingInfo()->usesAutodiff(
            [&] { return doesModuleUseAutodiff(irModule); });
    }

    auto context = state->getContext();

    // Combine all of the contents of IRGlobalHashedStringLiterals
    {
        StringSlicePool pool(StringSlicePool::Style::Empty);
        for (IRModule* irModule : userModules)
        {
            findGlobalHashedStringLiterals(irModule, pool);
        }
        addGlobalHashedStringLiterals(pool, state->irModule);
    }

    // Set up shared and builder insert point

    context->shared = sharedContext;
    context->builder = &sharedContext->builderStorage;

    context->builder->setInsertInto(context->getModule()->getModuleInst());

    // Next, we make sure to clone the global value for
    // the entry point function itself, and rely on
    // this step to recursively copy over anything else
    // it might reference.
    //
    // Note: We query the mangled name of the entry point from
    // the `program` instead of the `entryPoint` directly,
    // because the `program` will include any specialization
    // arguments which might end up affecting the mangled
    // entry point name.
    //

    initializeTranslationDictionary(context->getModule());

    List<IRFunc*> irEntryPoints;
    for (auto entryPointIndex : codeGenContext->getEntryPointIndices())
    {
        auto entryPointMangledName = program->getEntryPointMangledName(entryPointIndex);
        auto nameOverride = program->getEntryPointNameOverride(entryPointIndex);
        auto entryPoint = program->getEntryPoint(entryPointIndex).get();

        // An entry point that cannot be specialized has been reported and is left out.
        if (auto irEntryPoint = specializeIRForEntryPoint(
                context,
                entryPointMangledName,
                entryPoint,
                nameOverride.getUnownedSlice()))
        {
            irEntryPoints.add(irEntryPoint);
        }
    }

    // Layout information for global shader parameters is also required,
    // and in particular every global parameter that is part of the layout
    // should be present in the initial IR module so that steps that
    // need to operate on all the global parameters can do so.
    //
    IRVarLayout* irGlobalScopeVarLayout = nullptr;
    if (irModuleForLayout)
    {
        if (auto irGlobalScopeLayoutDecoration =
                irModuleForLayout->getModuleInst()->findDecoration<IRLayoutDecoration>())
        {
            auto irOriginalGlobalScopeVarLayout = irGlobalScopeLayoutDecoration->getLayout();
            irGlobalScopeVarLayout =
                cast<IRVarLayout>(cloneValue(context, irOriginalGlobalScopeVarLayout));
        }
    }

    // Clone additional insts that should be included in the linked IR module
    // even if they are not being directly referenced.
    for (IRModule* irModule : userModules)
    {
        for (auto inst : irModule->getGlobalInsts())
        {
            switch (inst->getOp())
            {
            default:
                break;
            case kIROp_BindGlobalGenericParam:
                // Bindings for global generic parameters are currently represented
                // as stand-alone global-scope instructions in the IR module for
                // `SpecializedComponentType`s. These instructions are required for
                // correct codegen, and so we must make sure to copy them all over,
                // even though they are not directly referenced.
                //
                // TODO: We should change these to decorations, akin to how
                // `[bindExistentialSlots(...)]` works, so that they can be attached
                // to the relevant parameters and cloned via `cloneExtraDecorations`.
                // In the long run we do not want to *ever* iterate over all the
                // instructions in all the input modules.
                [[fallthrough]];
            case kIROp_DebugSource:
                // Need to list all source files in the debug source file list,
                // regardless if the source files participate in the line table or not.
                cloneValue(context, inst);
                break;
            case kIROp_DebugBuildIdentifier:
                // The debug build identifier won't be referenced by anything,
                // but we still need to keep it around if it is in the IR.
                cloneValue(context, inst);
                break;
            case kIROp_DebugCompilationUnit:
                // DebugCompilationUnit references a DebugSource; clone it along with source.
                cloneValue(context, inst);
                break;
            }
        }
    }

    bool shouldCopyGlobalParams =
        linkage->m_optionSet.getBoolOption(CompilerOptionName::PreserveParameters);

    // The code of one entry point for a graphics target holds what the entry point uses: an
    // exported function or constant that it does not use is not part of it, unless the target
    // profile is a library. Such exports are linked where linked code uses them, not kept alive
    // (Unity exports the keywords of each variant, which would otherwise all reach its output).
    // The exports of a whole program, and those that CPU and CUDA targets need, are kept.
    bool keepExports = true;
    if (codeGenContext->getShared()->isEntryPointResult &&
        (isD3DTarget(targetReq) || isKhronosTarget(targetReq) || isMetalTarget(targetReq) ||
         isWGPUTarget(targetReq)))
    {
        const char* profileName = targetReq->getOptionSet().getProfile().getName();
        keepExports = profileName && strncmp(profileName, "lib_", 4) == 0;
    }

    HashSet<IRInst*> extraInstsToClone;
    auto cloneAndKeepAlive = [&](IRInst* inst)
    {
        if (!inst || !extraInstsToClone.add(inst))
            return;

        auto cloned = cloneValue(context, inst);
        if (!cloned->findDecorationImpl(kIROp_KeepAliveDecoration))
        {
            context->builder->addKeepAliveDecoration(cloned);
        }
    };

    for (IRModule* irModule : irModules)
    {
        auto linkingInfo = irModule->_getOrCreateLinkingInfo();

        // We need to copy over exported symbols, any global parameters if preserve-params option
        // is set, and specific known builtins that must be present even when not referenced from
        // the entry-point clone graph.
        if (keepExports)
        {
            for (auto inst : linkingInfo->getHLSLExports())
                cloneAndKeepAlive(inst);
        }

        if (shouldCopyGlobalParams)
        {
            for (auto inst : linkingInfo->getGlobalParams())
                cloneAndKeepAlive(inst);
        }

        for (auto inst : linkingInfo->getKnownBuiltins())
        {
            auto knownBuiltin = inst->findDecoration<IRKnownBuiltinDecoration>();
            if (knownBuiltin && knownBuiltin->getName() == KnownBuiltinDeclName::NullDifferential)
                cloneAndKeepAlive(inst);
        }
    }

    // In previous steps, we have skipped cloning the witness table entries, and
    // registered any used witness table entry keys to context->deferredWitnessTableEntryKeys
    // for on-demand cloning. Now we will use the deferred keys to clone the witness table
    // entries that are referenced.
    cloneUsedWitnessTableEntries(context);

    // It is possible that metadata has been attached to the input modules
    // themselves, which should be copied over to the output module.
    //
    // In cases where multiple input modules specify the same metadata
    // decoration, we will need rules to merge such decorations according
    // to opcode-specific policy (e.g., a `[maxStackSizeRequired(...)]`
    // decoration might use a maximum over all specified values, while a
    // `[assumedWaveSize(...)]` decoration might require that all specified
    // values match exactly).
    //
    for (IRModule* irModule : userModules)
    {
        for (auto decoration : irModule->getModuleInst()->getDecorations())
        {
            switch (decoration->getOp())
            {
            case kIROp_NVAPISlotDecoration:
                {
                    // For now we just clone every decoration we see,
                    // which means that an arbitrary one will end up
                    // "winning" and being the one found by searches
                    // in later code.
                    //
                    // TODO: need validation to check if decorations are
                    // consistent with one another, in the case where
                    // multiple input modules have matching decorations.
                    //
                    auto cloned = cloneInst(context, context->builder, decoration);
                    cloned->insertAtStart(state->irModule->getModuleInst());
                }
                break;

            default:
                break;
            }
        }
    }

    // Specialize target_switch branches to use the best branch for the target.
    specializeTargetSwitch(targetReq, state->irModule, codeGenContext->getSink());

    // Diagnose on unresolved symbols if we are compiling into a target that does
    // not allow incomplete symbols.
    // At this point, we should not see any [import] symbols that does not have a
    // definition.
    diagnoseUnresolvedSymbols(targetReq, codeGenContext->getSink(), state->irModule);

    // Rewrite direct GLSL atomic-counter globals that reached the linked IR. No target consumes
    // this placeholder directly: SPIR-V cannot represent it, while targets such as HLSL need the
    // equivalent storage-buffer representation. The direct global's type opcode selects this
    // existing legalization path. Unlike the ray-location rewrite, detecting it requires only this
    // cheap global-instruction scan, which is a no-op for every module without such a global.
    replaceGLSLAtomicUintGlobals(context, state->irModule);

    // TODO: *technically* we should consider the case where
    // we have global variables with initializers, since
    // these should get run whether or not the entry point
    // references them.
    //
    // Or alternatively we can define by fiat that the initializers
    // on global variables get run at an unspecified time between
    // program startup and the first access to a given global.
    // Such a definition gives us the freedom to eliminate globals
    // that are never accessed, while still doing "eager"
    // initialization for globals that are referenced (instead of
    // having to add the overhead of lazy initialization a la
    // function-`static` variables).

    // The symbol lists of the library table are shared with other links: drop this link's
    // references to them while the table is still locked.
    if (sharedContext->librarySymbols)
    {
        sharedContext->symbols.clear();
        sharedContext->librarySymbols = nullptr;
    }

    // Now that we've cloned the entry point and everything
    // it refers to, we can package up the data we return
    // to the caller.
    //
    LinkedIR linkedIR;
    linkedIR.module = state->irModule;
    linkedIR.globalScopeVarLayout = irGlobalScopeVarLayout;
    linkedIR.entryPoints = irEntryPoints;
    return linkedIR;
}


struct IRPrelinkContext : IRSpecContext
{
    // The overriding logic for cloning an external symbol during prelinking stage.
    // We only want to clone the body of a function if it is marked as unsafeForceInlineEarly.
    // For anything else, we just clone a declaration without body, and mark it as [Import].
    //
    virtual IRInst* maybeCloneValue(IRInst* originalVal) override
    {
        // If `originalVal` has a linkage, and the current module already contains
        // a symbol with the same mangled name, then we will skip and return that
        // prexisting val.
        if (auto linkage = originalVal->findDecoration<IRLinkageDecoration>())
        {
            RefPtr<IRSpecSymbol> symbol;
            if (shared->symbols.tryGetValue(linkage->getMangledName(), symbol))
            {
                return symbol->irGlobalValue;
            }
        }

        // If this is referencing a global value with linkage but that global value does not
        // exist in the current module, then we will clone a declaration of it and mark it
        // [Import].
        //
        auto completeClonedInst = [&](IRInst* inst)
        {
            String mangledName;
            ShortList<IRInst*> decorsToRemove;
            bool hasImportDecor = false;
            for (auto decor : inst->getDecorations())
            {
                if (auto exportDecor = as<IRExportDecoration>(decor))
                {
                    mangledName = exportDecor->getMangledName();
                    decorsToRemove.add(exportDecor);
                }
                else if (auto importDecor = as<IRImportDecoration>(decor))
                {
                    hasImportDecor = true;
                    // We register [Import]-origin clones too, not just [Export]-origin ones: a
                    // helper cloned once under [Import] must be reused -- not re-cloned -- when a
                    // later transitive closure in the same prelink pass reaches the same mangled
                    // name, or checkIRDuplicate fires. When both decorations are present [Export]
                    // wins the key independently of iteration order, because the [Export] branch
                    // assigns unconditionally while this one assigns only when the key is unset.
                    if (!mangledName.getLength())
                        mangledName = importDecor->getMangledName();
                }
            }
            if (mangledName.getLength() && !hasImportDecor)
            {
                builder->addImportDecoration(inst, mangledName.getUnownedSlice());
            }
            for (auto decor : decorsToRemove)
            {
                decor->removeFromParent();
            }
            if (mangledName.getLength())
            {
                // Register the symbol in the shared context, so we don't
                // clone any symbols with the same mangled name again.
                RefPtr<IRSpecSymbol> symbol = new IRSpecSymbol();
                symbol->nextWithSameName = nullptr;
                symbol->irGlobalValue = inst;
                shared->symbols[mangledName] = symbol;
            }
            return inst;
        };

        auto builderForClone = builder;
        if (as<IRModuleInst>(originalVal->getParent()))
        {
            // If we are cloning a global value, we will use the module builder.
            builderForClone = &shared->builderStorage;
        }
        IRInst* clonedInst = nullptr;
        switch (originalVal->getOp())
        {
        case kIROp_Generic:
        case kIROp_GlobalVar:
        case kIROp_GlobalParam:
        case kIROp_GlobalConstant:
        case kIROp_StructKey:
        case kIROp_InterfaceRequirementEntry:
        case kIROp_GlobalGenericParam:
        case kIROp_InterfaceType:
            return completeClonedInst(
                cloneGlobalValueImpl(this, originalVal, IROriginalValuesForClone(originalVal)));
        case kIROp_WitnessTable:
            {
                auto witnessTable = as<IRWitnessTable>(originalVal);
                clonedInst = builderForClone->createWitnessTable(
                    cloneType(this, (IRType*)witnessTable->getConformanceType()),
                    cloneType(this, witnessTable->getConcreteType()));
                break;
            }
        case kIROp_Func:
            // For functions, we will clone the full body only if it is [unsafeForceInlineEarly].
            if (originalVal->findDecoration<IRUnsafeForceInlineEarlyDecoration>())
            {
                return completeClonedInst(
                    cloneGlobalValueImpl(this, originalVal, IROriginalValuesForClone(originalVal)));
            }
            else
            {
                clonedInst = builderForClone->createFunc();
            }
            break;
        case kIROp_StructType:
            clonedInst = builderForClone->createStructType();
            break;
        case kIROp_ClassType:
            clonedInst = builderForClone->createClassType();
            break;
        case kIROp_EnumType:
            clonedInst = builderForClone->createEnumType(
                cloneType(this, (IRType*)cast<IREnumType>(originalVal)->getOperand(0)));
            break;
        default:
            return completeClonedInst(IRSpecContext::maybeCloneValue(originalVal));
        }

        // Clone without body.
        registerClonedValue(this, clonedInst, IROriginalValuesForClone(originalVal));
        clonedInst->setFullType(cloneType(this, originalVal->getFullType()));

        // Clone decorations
        cloneDecorations(this, clonedInst, originalVal);
        completeClonedInst(clonedInst);
        return clonedInst;
    }
};

void prelinkIR(Module* module, IRModule* irModule, const List<IRInst*>& externalSymbolsToLink)
{
    // Setup environment.
    IRSharedSpecContext sharedContext;
    sharedContext.builderStorage = IRBuilder(irModule->getModuleInst());
    sharedContext.module = irModule;
    sharedContext.useAutodiff = doesModuleUseAutodiff(irModule);

    IRPrelinkContext specContext;
    specContext.builder = &sharedContext.builderStorage;
    specContext.env = &sharedContext.globalEnv;
    specContext.shared = &sharedContext;
    specContext.irModules.add(module->getIRModule());
    for (auto importedModule : module->getModuleDependencies())
    {
        if (importedModule->getIRModule())
            specContext.irModules.add(importedModule->getIRModule());
    }
    auto linkage = module->getLinkage();
    auto globalSession = static_cast<Session*>(linkage->getGlobalSession());
    List<IRModule*> builtinModules;
    for (auto& m : globalSession->coreModules)
        builtinModules.add(m->getIRModule());

    // Prelink can pull in dependencies from any available input module, not only the modules
    // that directly own `externalSymbolsToLink`. Build linking info for all stable input modules
    // before cloning. Do not build it for `irModule` itself here: prelink will mutate it by
    // replacing declarations with cloned definitions, and linking info assumes the module does
    // not change after it is built.
    HashSet<IRModule*> inputModules;
    for (auto inputModule : specContext.irModules)
    {
        if (inputModule)
            inputModules.add(inputModule);
    }
    for (auto inputModule : builtinModules)
    {
        if (inputModule)
            inputModules.add(inputModule);
    }
    for (auto inputModule : inputModules)
    {
        if (inputModule != irModule)
            inputModule->_ensureLinkingInfo();
    }

    // First, register all external symbols in the current module.
    insertGlobalValueSymbols(&sharedContext, irModule);

    for (auto originalInst : externalSymbolsToLink)
    {
        // originalInst is the function in the imported module to clone.
        // We should lookup the inst in the current module with the same mangled name,
        // that's the inst we want to remove and replace with the cloned inst.
        auto mangledName = getMangledName(originalInst);
        auto existingInst = specContext.findSymbols(mangledName)->irGlobalValue;
        specContext.shared->symbols.remove(mangledName);
        specContext.builder->setInsertBefore(existingInst);

        // Strip the linkage decoration from existingInst so that checkIRDuplicate
        // won't find a name conflict when the clone is created.
        // We intentionally keep existingInst in the module tree so that its children
        // (e.g. Specialize insts inside a Generic's body that reference the Generic
        // itself) remain connected to the module during replaceUsesWith. Removing it
        // from parent would orphan the entire subtree and crash the dedup/hoisting
        // logic when it encounters those children as users with no module.
        if (auto linkageDecor = existingInst->findDecoration<IRLinkageDecoration>())
            linkageDecor->removeAndDeallocate();

        auto cloned = cloneValue(&specContext, originalInst);
        existingInst->replaceUsesWith(cloned);
        existingInst->removeAndDeallocate();
    }
}

struct ReplaceGlobalConstantsPass
{
    void process(IRModule* module)
    {
        _processInstRec(module->getModuleInst());

        for (auto inst : instsToRemove)
            inst->removeAndDeallocate();
    }

    List<IRInst*> instsToRemove;

    void _processInstRec(IRInst* inst)
    {
        if (auto globalConstant = as<IRGlobalConstant>(inst))
        {
            if (auto val = globalConstant->getValue())
            {
                // Attempt to transfer the name hint from the global
                // constant to its value. If multiple constants
                // have the same value, then the first one will "win"
                // and transfer its name over.
                //
                if (auto nameHint = globalConstant->findDecoration<IRNameHintDecoration>())
                {
                    if (!val->findDecoration<IRNameHintDecoration>())
                    {
                        nameHint->removeFromParent();
                        nameHint->insertAtStart(val);
                    }
                }

                // Replace the global constant
                globalConstant->replaceUsesWith(val);
                instsToRemove.add(globalConstant);
            }
        }

        for (auto child : inst->getDecorationsAndChildren())
        {
            _processInstRec(child);
        }
    }
};

void replaceGlobalConstants(IRModule* module)
{
    ReplaceGlobalConstantsPass pass;
    pass.process(module);
}


} // namespace Slang
