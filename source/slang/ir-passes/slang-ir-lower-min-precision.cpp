// slang-ir-lower-min-precision.cpp

#include "slang-ir-lower-min-precision.h"

#include "slang/ir/slang-ir-insts.h"
#include "slang/ir/slang-ir.h"

namespace Slang
{
// Overview: the pass replaces the three 16-bit scalar type instructions (`half`, `int16_t`,
// `uint16_t`) with `float`, `int` and `uint`. Types are hoistable, so `replaceUsesWith` also
// re-deduplicates every type built from them (`vector<half,2>` becomes `vector<float,2>`, ...),
// and every instruction typed by a lowered type (literals, casts, loads) simply sees the new
// type operand. Integer literals store their value at full width, so a literal of a 16-bit
// type needs no value rewrite.
//
// Type tests (`T is half`, `TypeEquals`) are folded before the replacement, because the
// replacement would otherwise make `half` equal `float`; see `foldTypeTestsAgainstLoweredTypes`.
// Nothing after this pass creates a 16-bit type, since the pass runs before specialization and
// the lowered types no longer exist in the module for specialization to reintroduce.

static bool isLoweredScalarType(IRInst* inst, bool lowerHalf)
{
    switch (inst->getOp())
    {
    case kIROp_HalfType:
        return lowerHalf;
    case kIROp_Int16Type:
    case kIROp_UInt16Type:
        return true;
    default:
        return false;
    }
}

/// Whether `type` is, or is built from, a type this pass replaces (`vector<half,2>`, ...).
static bool containsLoweredType(IRInst* type, bool lowerHalf, HashSet<IRInst*>& visited)
{
    if (!type || !as<IRType>(type) || !visited.add(type))
        return false;
    if (isLoweredScalarType(type, lowerHalf))
        return true;
    for (UInt i = 0; i < type->getOperandCount(); i++)
    {
        if (containsLoweredType(type->getOperand(i), lowerHalf, visited))
            return true;
    }
    return false;
}

static bool containsLoweredType(IRInst* type, bool lowerHalf)
{
    HashSet<IRInst*> visited;
    return containsLoweredType(type, lowerHalf, visited);
}

/// The type a `TypeEquals` operand stands for: the operand itself when it is a type, else its
/// type (as in the peephole folding of `TypeEquals`).
static IRInst* getComparedType(IRInst* operand)
{
    auto fullType = operand->getFullType();
    if (!fullType || as<IRTypeType>(fullType) || as<IRTypeKind>(fullType))
        return operand;
    return fullType;
}

/// Fold the type tests in `module` that compare a type containing a 16-bit type with one that
/// contains none, such as `T is half` in a core-module function that `float` code calls. Once
/// this pass has run no 16-bit type remains, so such a test is false. Folding it first keeps the
/// replacement below from turning `half` into `float` and making the test true, which would
/// send `float` code down the 16-bit path (`copysign` would mask with 16-bit sign bits).
static void foldTypeTestsAgainstLoweredTypes(IRModule* module, bool lowerHalf)
{
    List<IRInst*> foldable;
    List<IRInst*> workList;
    workList.add(module->getModuleInst());
    while (workList.getCount())
    {
        auto inst = workList.getLast();
        workList.removeLast();

        IRInst* left = nullptr;
        IRInst* right = nullptr;
        if (auto typeEquals = as<IRTypeEquals>(inst))
        {
            left = getComparedType(typeEquals->getOperand(0));
            right = getComparedType(typeEquals->getOperand(1));
        }
        else if (auto isType = as<IRIsType>(inst))
        {
            left = isType->getValue()->getDataType();
            right = isType->getTypeOperand();
        }
        if (left && right &&
            containsLoweredType(left, lowerHalf) != containsLoweredType(right, lowerHalf))
            foldable.add(inst);

        for (auto child : inst->getChildren())
            workList.add(child);
    }

    if (foldable.getCount() == 0)
        return;
    IRBuilder builder(module);
    auto falseValue = builder.getBoolValue(false);
    for (auto inst : foldable)
    {
        inst->replaceUsesWith(falseValue);
        inst->removeAndDeallocate();
    }
}

void lowerMinPrecisionTypes(IRModule* module, bool lowerHalf)
{
    foldTypeTestsAgainstLoweredTypes(module, lowerHalf);

    IRBuilder builder(module);
    builder.setInsertInto(module);

    // Collect first: replacing a type re-deduplicates its hoistable users (vectors, matrices,
    // pointers, ...) at module scope, which would otherwise mutate the list being walked.
    List<IRInst*> halfTypes;
    List<IRInst*> int16Types;
    List<IRInst*> uint16Types;
    for (auto inst : module->getGlobalInsts())
    {
        switch (inst->getOp())
        {
        case kIROp_HalfType:
            if (lowerHalf)
                halfTypes.add(inst);
            break;
        case kIROp_Int16Type:
            int16Types.add(inst);
            break;
        case kIROp_UInt16Type:
            uint16Types.add(inst);
            break;
        default:
            break;
        }
    }

    auto replaceAll = [&](List<IRInst*>& types, BaseType to)
    {
        if (types.getCount() == 0)
            return;
        IRInst* replacement = builder.getBasicType(to);
        for (auto type : types)
            type->replaceUsesWith(replacement);
    };
    replaceAll(halfTypes, BaseType::Float);
    replaceAll(int16Types, BaseType::Int);
    replaceAll(uint16Types, BaseType::UInt);
}
} // namespace Slang
