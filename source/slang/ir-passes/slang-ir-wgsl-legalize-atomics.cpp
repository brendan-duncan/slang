// slang-ir-wgsl-legalize-atomics.cpp

#include "slang-ir-wgsl-legalize-atomics.h"

#include "slang/ir/slang-ir-insts.h"
#include "slang/ir/slang-ir-util.h"
#include "slang/ir/slang-ir.h"

namespace Slang
{
static bool isAtomicOp(IROp op)
{
    switch (op)
    {
    case kIROp_AtomicLoad:
    case kIROp_AtomicStore:
    case kIROp_AtomicExchange:
    case kIROp_AtomicCompareExchange:
    case kIROp_AtomicAdd:
    case kIROp_AtomicSub:
    case kIROp_AtomicAnd:
    case kIROp_AtomicOr:
    case kIROp_AtomicXor:
    case kIROp_AtomicMin:
    case kIROp_AtomicMax:
    case kIROp_AtomicInc:
    case kIROp_AtomicDec:
        return true;
    default:
        return false;
    }
}

static bool isAddressInst(IRInst* inst)
{
    switch (inst->getOp())
    {
    case kIROp_GetElementPtr:
    case kIROp_FieldAddress:
    case kIROp_RWStructuredBufferGetElementPtr:
        return true;
    default:
        return false;
    }
}

static bool isAtomicLeafType(IRType* type)
{
    switch (type->getOp())
    {
    case kIROp_IntType:
    case kIROp_UIntType:
        return true;
    default:
        return false;
    }
}

struct WGSLAtomicsContext
{
    IRModule* module;
    IRBuilder builder;

    explicit WGSLAtomicsContext(IRModule* inModule)
        : module(inModule), builder(inModule)
    {
    }

    IRType* getAtomicType(IRType* elementType)
    {
        return builder.getType(kIROp_AtomicType, elementType);
    }

    // Storage copies of structs: integer fields become `atomic<T>`, other fields keep their type.
    Dictionary<IRInst*, IRStructType*> atomicStructs;
    HashSet<IRInst*> atomicStructSet;

    // `uint` -> `atomic<uint>`, `uint[N]` -> `atomic<uint>[N]` (recursively), and a struct with
    // integer fields -> a copy whose integer fields are atomic. Null if nothing can be atomic.
    IRType* makeAtomicStorageType(IRType* type)
    {
        if (as<IRAtomicType>(type) || atomicStructSet.contains(type))
            return type;
        if (isAtomicLeafType(type))
            return getAtomicType(type);
        if (auto arrayType = as<IRArrayTypeBase>(type))
        {
            auto element = makeAtomicStorageType(arrayType->getElementType());
            if (!element)
                return nullptr;
            return builder.getArrayTypeBase(
                arrayType->getOp(),
                element,
                arrayType->getElementCount(),
                arrayType->getArrayStride());
        }
        if (auto structType = as<IRStructType>(type))
        {
            if (auto existing = atomicStructs.tryGetValue(structType))
                return *existing;
            bool hasAtomicField = false;
            for (auto field : structType->getFields())
            {
                if (isAtomicLeafType(field->getFieldType()))
                    hasAtomicField = true;
            }
            if (!hasAtomicField)
                return nullptr;

            IRBuilder structBuilder(module);
            structBuilder.setInsertBefore(structType);
            auto newStruct = structBuilder.createStructType();
            if (auto nameHint = structType->findDecoration<IRNameHintDecoration>())
                structBuilder.addNameHintDecoration(
                    newStruct,
                    (String(nameHint->getName()) + "_atomic").getUnownedSlice());
            for (auto field : structType->getFields())
            {
                IRType* fieldType = field->getFieldType();
                if (isAtomicLeafType(fieldType))
                    fieldType = structBuilder.getType(kIROp_AtomicType, fieldType);
                structBuilder.createStructField(newStruct, field->getKey(), fieldType);
            }
            atomicStructs[structType] = newStruct;
            atomicStructSet.add(newStruct);
            return newStruct;
        }
        return nullptr;
    }

    static IRType* getPointee(IRInst* ptr)
    {
        auto ptrType = as<IRPtrTypeBase>(ptr->getDataType());
        return ptrType ? ptrType->getValueType() : nullptr;
    }

    bool isAtomicStorage(IRType* type)
    {
        return type && (as<IRAtomicType>(type) || atomicStructSet.contains(type));
    }

    // Loads a value of `valueType` from atomic storage: atomicLoad for atomic leaves, per field for
    // atomic structs (WGSL cannot load a struct with atomic members as a whole).
    IRInst* emitLoadFromStorage(IRType* valueType, IRInst* ptr)
    {
        auto pointee = getPointee(ptr);
        if (as<IRAtomicType>(pointee))
            return emitAtomicLoad(valueType, ptr);
        auto valueStruct = as<IRStructType>(valueType);
        if (valueStruct && atomicStructSet.contains(pointee))
        {
            List<IRInst*> fields;
            for (auto field : valueStruct->getFields())
            {
                auto fieldPtr = builder.emitFieldAddress(ptr, field->getKey());
                fields.add(emitLoadFromStorage(field->getFieldType(), fieldPtr));
            }
            return builder.emitMakeStruct(valueType, fields);
        }
        return builder.emitLoad(valueType, ptr);
    }

    void emitStoreToStorage(IRInst* ptr, IRInst* value)
    {
        auto pointee = getPointee(ptr);
        if (as<IRAtomicType>(pointee))
        {
            builder.emitAtomicStore(ptr, value, relaxedOrder());
            return;
        }
        auto valueStruct = as<IRStructType>(value->getDataType());
        if (valueStruct && atomicStructSet.contains(pointee))
        {
            for (auto field : valueStruct->getFields())
            {
                auto fieldPtr = builder.emitFieldAddress(ptr, field->getKey());
                auto fieldValue = builder.emitFieldExtract(field->getFieldType(), value, field->getKey());
                emitStoreToStorage(fieldPtr, fieldValue);
            }
            return;
        }
        builder.emitStore(ptr, value);
    }

    // Walks an atomic operation's pointer back to the global it addresses.
    IRInst* findRoot(IRInst* ptr)
    {
        while (ptr && isAddressInst(ptr))
            ptr = ptr->getOperand(0);
        if (as<IRGlobalVar>(ptr) || as<IRGlobalParam>(ptr))
            return ptr;
        return nullptr;
    }

    IRType* makeAtomicBufferType(IRType* bufferType)
    {
        IRType* elementType = nullptr;
        IROp op = kIROp_HLSLRWStructuredBufferType;
        IRInst* layout = builder.getType(kIROp_DefaultBufferLayoutType);
        if (auto sb = as<IRHLSLStructuredBufferTypeBase>(bufferType))
        {
            elementType = sb->getElementType();
            op = sb->getOp();
            if (sb->getOperandCount() > 1)
                layout = sb->getOperand(1);
        }
        else if (auto bab = as<IRByteAddressBufferTypeBase>(bufferType))
        {
            elementType = builder.getUIntType();
            op = bab->getOp() == kIROp_HLSLUnsizedRWByteAddressBufferType
                     ? kIROp_HLSLUnsizedRWStructuredBufferType
                     : kIROp_HLSLRWStructuredBufferType;
        }
        if (!elementType)
            return nullptr;
        auto atomicElement = makeAtomicStorageType(elementType);
        if (!atomicElement)
            return nullptr;
        IRInst* operands[2] = {atomicElement, layout};
        return (IRType*)builder.getType(op, 2, operands);
    }

    IRInst* relaxedOrder() { return builder.getIntValue(builder.getIntType(), kIRMemoryOrder_Relaxed); }

    IRInst* emitAtomicLoad(IRType* valueType, IRInst* ptr)
    {
        IRInst* args[] = {ptr, relaxedOrder()};
        return builder.emitIntrinsicInst(valueType, kIROp_AtomicLoad, 2, args);
    }

    // Rewrites the users of `addr`, whose pointee became atomic storage, so they stay valid.
    void fixUses(IRInst* addr)
    {
        List<IRUse*> uses;
        for (auto use = addr->firstUse; use; use = use->nextUse)
            uses.add(use);

        for (auto use : uses)
        {
            auto user = use->getUser();
            builder.setInsertBefore(user);
            switch (user->getOp())
            {
            case kIROp_GetElementPtr:
            case kIROp_FieldAddress:
            case kIROp_RWStructuredBufferGetElementPtr:
                if (use == user->getOperands())
                {
                    if (auto ptrType = as<IRPtrTypeBase>(user->getDataType()))
                    {
                        if (auto atomicValueType = makeAtomicStorageType(ptrType->getValueType()))
                            user->setFullType(builder.getPtrType(atomicValueType, ptrType));
                    }
                    fixUses(user);
                }
                break;
            case kIROp_Load:
                if (isAtomicStorage(getPointee(addr)))
                {
                    auto value = emitLoadFromStorage(user->getDataType(), addr);
                    user->replaceUsesWith(value);
                    user->removeAndDeallocate();
                }
                break;
            case kIROp_Store:
                if (use == user->getOperands() && isAtomicStorage(getPointee(addr)))
                {
                    emitStoreToStorage(addr, user->getOperand(1));
                    user->removeAndDeallocate();
                }
                break;
            case kIROp_RWStructuredBufferLoad:
            case kIROp_StructuredBufferLoad:
                if (use == user->getOperands())
                {
                    auto elementPtr = builder.emitRWStructuredBufferGetElementPtr(addr, user->getOperand(1));
                    if (isAtomicStorage(getPointee(elementPtr)))
                    {
                        auto value = emitLoadFromStorage(user->getDataType(), elementPtr);
                        user->replaceUsesWith(value);
                        user->removeAndDeallocate();
                    }
                    else
                    {
                        elementPtr->removeAndDeallocate();
                    }
                }
                break;
            case kIROp_RWStructuredBufferStore:
                if (use == user->getOperands())
                {
                    auto elementPtr = builder.emitRWStructuredBufferGetElementPtr(addr, user->getOperand(1));
                    emitStoreToStorage(elementPtr, user->getOperand(2));
                    user->removeAndDeallocate();
                }
                break;
            case kIROp_ByteAddressBufferLoad:
                if (use == user->getOperands() && isAtomicLeafType(user->getDataType()))
                {
                    auto index = builder.emitDiv(
                        user->getOperand(1)->getDataType(),
                        user->getOperand(1),
                        builder.getIntValue(user->getOperand(1)->getDataType(), 4));
                    auto elementPtr = builder.emitRWStructuredBufferGetElementPtr(addr, index);
                    auto value = emitAtomicLoad(builder.getUIntType(), elementPtr);
                    if (user->getDataType() != value->getDataType())
                        value = builder.emitBitCast(user->getDataType(), value);
                    user->replaceUsesWith(value);
                    user->removeAndDeallocate();
                }
                break;
            case kIROp_ByteAddressBufferStore:
                if (use == user->getOperands())
                {
                    auto stored = user->getOperand(2);
                    if (!isAtomicLeafType(stored->getDataType()))
                        break;
                    if (stored->getDataType()->getOp() != kIROp_UIntType)
                        stored = builder.emitBitCast(builder.getUIntType(), stored);
                    auto index = builder.emitDiv(
                        user->getOperand(1)->getDataType(),
                        user->getOperand(1),
                        builder.getIntValue(user->getOperand(1)->getDataType(), 4));
                    auto elementPtr = builder.emitRWStructuredBufferGetElementPtr(addr, index);
                    builder.emitAtomicStore(elementPtr, stored, relaxedOrder());
                    user->removeAndDeallocate();
                }
                break;
            default:
                break;
            }
        }
    }

    void processRoot(IRInst* root)
    {
        auto rootType = root->getFullType();
        if (auto globalVar = as<IRGlobalVar>(root))
        {
            // groupshared variables have a `@GroupShared` rate-qualified pointer type.
            IRInst* rate = nullptr;
            if (auto rateQualified = as<IRRateQualifiedType>(rootType))
            {
                rate = rateQualified->getRate();
                rootType = rateQualified->getValueType();
            }
            auto ptrType = as<IRPtrTypeBase>(rootType);
            if (!ptrType)
                return;
            auto atomicValueType = makeAtomicStorageType(ptrType->getValueType());
            if (!atomicValueType)
                return;
            builder.setInsertBefore(globalVar);
            IRType* newType = builder.getPtrType(atomicValueType, ptrType);
            if (rate)
                newType = builder.getRateQualifiedType((IRRate*)rate, newType);
            globalVar->setFullType(newType);
        }
        else
        {
            builder.setInsertBefore(root);
            auto atomicBufferType = makeAtomicBufferType(rootType);
            if (!atomicBufferType)
                return;
            root->setFullType(atomicBufferType);
        }
        fixUses(root);
    }

    void process()
    {
        HashSet<IRInst*> roots;
        List<IRInst*> orderedRoots;
        List<IRInst*> workList;
        workList.add(module->getModuleInst());
        while (workList.getCount())
        {
            auto inst = workList.getLast();
            workList.removeLast();
            if (isAtomicOp(inst->getOp()) && inst->getOperandCount() > 0)
            {
                if (auto root = findRoot(inst->getOperand(0)))
                {
                    if (roots.add(root))
                        orderedRoots.add(root);
                }
            }
            for (auto child : inst->getChildren())
                workList.add(child);
        }
        for (auto root : orderedRoots)
            processRoot(root);
    }
};

void legalizeWGSLAtomics(IRModule* module)
{
    WGSLAtomicsContext context(module);
    context.process();
}
} // namespace Slang
