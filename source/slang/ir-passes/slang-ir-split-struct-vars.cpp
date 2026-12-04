// slang-ir-split-struct-vars.cpp
#include "slang-ir-split-struct-vars.h"

#include "slang/ir/slang-ir-insts.h"
#include "slang/ir/slang-ir-util.h"
#include "slang/ir/slang-ir.h"

namespace Slang
{

// Returns true if every use of `addr` is a load, or the base of an address that is only loaded.
static bool isOnlyLoaded(IRInst* addr)
{
    for (auto use = addr->firstUse; use; use = use->nextUse)
    {
        auto user = use->getUser();
        switch (user->getOp())
        {
        case kIROp_Load:
            break;
        case kIROp_FieldAddress:
        case kIROp_GetElementPtr:
            if (use != user->getOperands() || !isOnlyLoaded(user))
                return false;
            break;
        default:
            return false;
        }
    }
    return true;
}

// Returns the struct type of `var` if it can be split, or null.
static IRStructType* getSplittableStructType(IRVar* var)
{
    auto ptrType = as<IRPtrType>(var->getDataType());
    if (!ptrType)
        return nullptr;
    auto structType = as<IRStructType>(ptrType->getValueType());
    if (!structType || !structType->getFields().getFirst())
        return nullptr;

    // Decorations can carry meaning for the whole variable (layout, semantics, debug info);
    // only a name hint is safe to drop or derive per field.
    for (auto decoration : var->getDecorations())
    {
        if (!as<IRNameHintDecoration>(decoration))
            return nullptr;
    }

    for (auto field : structType->getFields())
    {
        auto fieldType = field->getFieldType();
        if (!fieldType || as<IRVoidType>(fieldType) || isResourceType(fieldType))
            return nullptr;
    }

    // Only whole loads, whole stores into the variable, and field addresses based on it.
    bool hasFieldAddressNotOnlyLoaded = false;
    for (auto use = var->firstUse; use; use = use->nextUse)
    {
        auto user = use->getUser();
        switch (user->getOp())
        {
        case kIROp_Load:
            if (user->getOperandCount() != 1)
                return nullptr;
            break;
        case kIROp_Store:
            if (user->getOperandCount() != 2 || use != &as<IRStore>(user)->ptr)
                return nullptr;
            break;
        case kIROp_FieldAddress:
            if (use != user->getOperands())
                return nullptr;
            if (!isOnlyLoaded(user))
                hasFieldAddressNotOnlyLoaded = true;
            break;
        default:
            return nullptr;
        }
    }

    // When every field address is only loaded, `constructSSA` promotes the variable as a whole.
    if (!hasFieldAddressNotOnlyLoaded)
        return nullptr;
    return structType;
}

static void splitVar(IRVar* var, IRStructType* structType, List<IRVar*>& outNewVars)
{
    auto ptrType = as<IRPtrType>(var->getDataType());

    IRBuilder builder(var);
    builder.setInsertBefore(var);

    UnownedStringSlice varName;
    if (auto nameHint = var->findDecoration<IRNameHintDecoration>())
        varName = nameHint->getName();

    Dictionary<IRInst*, IRVar*> fieldVars;
    List<IRStructField*> fields;
    for (auto field : structType->getFields())
    {
        auto fieldType = field->getFieldType();
        auto fieldVar = builder.emitVar(fieldType, ptrType->getAddressSpace());
        // Match the type `emitFieldAddress` gives an address of this field, so uses of the
        // field address can be replaced without changing their type.
        fieldVar->setFullType(builder.getPtrType(
            fieldType,
            ptrType->getAccessQualifier(),
            ptrType->getAddressSpace(),
            ptrType->getDataLayout()));
        if (varName.getLength())
        {
            StringBuilder name;
            name << varName;
            if (auto keyName = field->getKey()->findDecoration<IRNameHintDecoration>())
                name << "_" << keyName->getName();
            builder.addNameHintDecoration(fieldVar, name.getUnownedSlice());
        }
        fieldVars[field->getKey()] = fieldVar;
        fields.add(field);
        outNewVars.add(fieldVar);
    }

    List<IRInst*> users;
    for (auto use = var->firstUse; use; use = use->nextUse)
        users.add(use->getUser());

    for (auto user : users)
    {
        builder.setInsertBefore(user);
        switch (user->getOp())
        {
        case kIROp_Load:
            {
                List<IRInst*> values;
                for (auto field : fields)
                    values.add(builder.emitLoad(fieldVars[field->getKey()]));
                user->replaceUsesWith(builder.emitMakeStruct(structType, values));
                break;
            }
        case kIROp_Store:
            {
                auto value = as<IRStore>(user)->getVal();
                for (auto field : fields)
                {
                    builder.emitStore(
                        fieldVars[field->getKey()],
                        builder.emitFieldExtract(field->getFieldType(), value, field->getKey()));
                }
                break;
            }
        case kIROp_FieldAddress:
            user->replaceUsesWith(fieldVars[as<IRFieldAddress>(user)->getField()]);
            break;
        default:
            SLANG_UNEXPECTED("unexpected use of a split struct variable");
        }
        user->removeAndDeallocate();
    }
    var->removeAndDeallocate();
}

bool splitStructVars(IRGlobalValueWithCode* func)
{
    List<IRVar*> workList;
    for (auto block : func->getBlocks())
    {
        for (auto inst : block->getChildren())
        {
            if (auto var = as<IRVar>(inst))
                workList.add(var);
        }
    }

    bool changed = false;
    for (Index i = 0; i < workList.getCount(); i++)
    {
        auto var = workList[i];
        auto structType = getSplittableStructType(var);
        if (!structType)
            continue;
        // New field vars of struct type are appended and considered in turn.
        splitVar(var, structType, workList);
        changed = true;
    }
    return changed;
}

} // namespace Slang
