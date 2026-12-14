// slang-ir-wgsl-legalize-atomics.cpp

#include "slang-ir-wgsl-legalize-atomics.h"

#include "slang/ir/slang-ir-insts.h"
#include "slang/ir/slang-ir-util.h"
#include "slang/ir/slang-ir.h"
#include "slang/slang-rich-diagnostics.h"

namespace Slang
{
// Overview. WGSL atomics apply only to `atomic<i32>`/`atomic<u32>` storage, so a memory object
// cannot be accessed both atomically and as a plain value. This pass finds every atomic op,
// walks its pointer back to the global it addresses (`findRoot`: only `GetElementPtr`,
// `FieldAddress` and `RWStructuredBufferGetElementPtr` chains ending at a global variable or
// global parameter), retypes that whole root to atomic storage (`makeAtomicStorageType`), and
// rewrites every other use of the root (`fixUses`) so it still type-checks.
//
// Consequences of promoting whole roots:
//  * Every 32-bit integer in the root is made atomic if any one of them is used atomically, so
//    plain loads and stores of those integers become `atomicLoad`/`atomicStore`. A struct is
//    copied to an `_atomic` variant whose integer fields (including integer arrays and nested
//    structs) are atomic; loads and stores of a whole such struct or small constant-size array
//    become per-field and per-element atomic accesses, so they are no longer a single atomic
//    operation.
//  * Only 32-bit integers are atomic leaves; 64-bit integers are never retyped (WGSL has no
//    64-bit atomics here).
//  * A vector of 32-bit integers becomes `array<atomic<T>, N>`, so an atomic on one component
//    (`InterlockedAdd(buffer[i].x, ...)`) is legal; whole-vector loads and stores become
//    per-component atomic accesses. Only where the layout cannot change: in workgroup memory any
//    vector, and as a storage-buffer element only 2- and 4-component vectors (`vec3` has a 16-byte
//    stride, `array<atomic<u32>, 3>` a 12-byte one). Vector fields of structs are never retyped
//    (alignment differs), so an atomic on one is still emitted unchanged.
//  * A `RWByteAddressBuffer` becomes a structured buffer of `atomic<u32>`. Load/Store of 32-bit
//    scalars and vectors of up to four words are split into per-word atomic accesses at byte
//    offset / 4, which assumes 4-byte-aligned offsets. If any other access shape is present
//    (`Load<T>` of a larger or aggregate type, ...), the buffer is left unconverted
//    (`canRetypeByteAddressBuffer`).
//
// Not supported, and not diagnosed: an atomic whose pointer reaches the global through a
// function parameter or any other pointer-valued instruction makes `findRoot` return null, so
// the op is skipped and the generated WGSL applies `atomic*` to non-atomic memory, which
// downstream WGSL validation rejects. Uses of a retyped root that are not listed in `fixUses`
// are likewise left unchanged.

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

static bool isAtomicAccessChainInst(IRInst* inst)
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

// Whether `type` can be stored as a WGSL atomic: the 32-bit integers, which are the only types
// WGSL allows inside `atomic<T>`.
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

// A byte-address buffer access that can be rewritten as one atomic access per 32-bit word.
static bool isWordAccessType(IRType* type)
{
    if (auto vectorType = as<IRVectorType>(type))
    {
        auto count = as<IRIntLit>(vectorType->getElementCount());
        if (!count || count->getValue() > 4)
            return false;
        type = vectorType->getElementType();
    }
    switch (type->getOp())
    {
    case kIROp_IntType:
    case kIROp_UIntType:
    case kIROp_FloatType:
        return true;
    default:
        return false;
    }
}

// `ByteAddressBufferStore` is (buffer, offset, alignment, value).
static IRInst* getByteAddressStoreValue(IRInst* store)
{
    return store->getOperand(store->getOperandCount() - 1);
}

// Whole-array copies of atomic arrays are unrolled element by element, so only small constant-size
// arrays are handled.
static const IRIntegerValue kMaxUnrolledAtomicArrayLength = 64;

static IRIntegerValue getUnrollableArrayLength(IRType* type)
{
    auto arrayType = as<IRArrayType>(type);
    if (!arrayType)
        return -1;
    auto count = as<IRIntLit>(arrayType->getElementCount());
    if (!count || count->getValue() > kMaxUnrolledAtomicArrayLength)
        return -1;
    return count->getValue();
}

// Which integer vectors may be retyped to `array<atomic<T>, N>` without changing the memory layout.
enum class VectorRetyping
{
    None,          // struct fields: a vector's alignment is larger than the array's
    TwoOrFour,     // storage-buffer elements: same size and stride for 2 and 4 components only
    Any,           // workgroup memory, which has no host-visible layout
};

static IRIntegerValue getRetypableVectorLength(IRType* type, VectorRetyping retyping)
{
    auto vectorType = as<IRVectorType>(type);
    if (!vectorType || retyping == VectorRetyping::None || !isAtomicLeafType(vectorType->getElementType()))
        return -1;
    auto count = as<IRIntLit>(vectorType->getElementCount());
    if (!count)
        return -1;
    auto length = count->getValue();
    if (retyping == VectorRetyping::TwoOrFour && length != 2 && length != 4)
        return -1;
    return length;
}

struct WGSLAtomicsContext
{
    IRModule* module;
    DiagnosticSink* sink;
    IRBuilder builder;

    WGSLAtomicsContext(IRModule* inModule, DiagnosticSink* inSink)
        : module(inModule), sink(inSink), builder(inModule)
    {
    }

    // The type an atomic operation reads or writes: its result, or for a store the stored value.
    static IRType* getAtomicValueType(IRInst* atomicOp)
    {
        if (atomicOp->getOp() == kIROp_AtomicStore && atomicOp->getOperandCount() > 1)
            return atomicOp->getOperand(1)->getDataType();
        return atomicOp->getDataType();
    }

    IRType* getAtomicType(IRType* elementType)
    {
        return builder.getType(kIROp_AtomicType, elementType);
    }

    // Storage copies of structs: integer fields become `atomic<T>`, other fields keep their type.
    Dictionary<IRInst*, IRStructType*> atomicStructs;
    HashSet<IRInst*> atomicStructSet;

    // `uint` -> `atomic<uint>`, `uint[N]` -> `atomic<uint>[N]`, and a struct -> a copy whose
    // integer fields (including integer arrays and nested structs) are atomic. Applied
    // recursively. Null if nothing can be atomic.
    IRType* makeAtomicStorageType(IRType* type, VectorRetyping vectors = VectorRetyping::Any)
    {
        if (as<IRAtomicType>(type) || atomicStructSet.contains(type))
            return type;
        if (isAtomicLeafType(type))
            return getAtomicType(type);
        auto vectorLength = getRetypableVectorLength(type, vectors);
        if (vectorLength >= 0)
        {
            return builder.getArrayType(
                getAtomicType(as<IRVectorType>(type)->getElementType()),
                builder.getIntValue(builder.getIntType(), vectorLength));
        }
        if (auto arrayType = as<IRArrayTypeBase>(type))
        {
            auto element = makeAtomicStorageType(arrayType->getElementType(), vectors);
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
            List<IRType*> fieldTypes;
            bool hasAtomicField = false;
            for (auto field : structType->getFields())
            {
                IRType* fieldType =
                    makeAtomicStorageType(field->getFieldType(), VectorRetyping::None);
                if (fieldType)
                    hasAtomicField = true;
                else
                    fieldType = field->getFieldType();
                fieldTypes.add(fieldType);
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
            Index fieldIndex = 0;
            for (auto field : structType->getFields())
                structBuilder.createStructField(newStruct, field->getKey(), fieldTypes[fieldIndex++]);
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
        if (!type)
            return false;
        if (auto arrayType = as<IRArrayTypeBase>(type))
            return isAtomicStorage(arrayType->getElementType());
        return as<IRAtomicType>(type) || atomicStructSet.contains(type);
    }

    // Loads a value of `valueType` from atomic storage: atomicLoad for atomic leaves, per field for
    // atomic structs and per element for atomic arrays (WGSL cannot load a composite with atomic
    // members as a whole). Consequently a struct or array load is a sequence of independent
    // atomic loads, not one atomic operation. `emitStoreToStorage` is the matching store.
    IRInst* emitLoadFromStorage(IRType* valueType, IRInst* ptr)
    {
        auto pointee = getPointee(ptr);
        if (as<IRAtomicType>(pointee))
            return emitAtomicLoad(valueType, ptr);
        if (auto vectorType = as<IRVectorType>(valueType); vectorType && isAtomicStorage(pointee))
        {
            List<IRInst*> components;
            for (IRIntegerValue i = 0; i < getIntVal(vectorType->getElementCount()); i++)
                components.add(emitAtomicLoad(
                    vectorType->getElementType(),
                    builder.emitElementAddress(ptr, i)));
            return builder.emitMakeVector(valueType, components);
        }
        auto length = getUnrollableArrayLength(valueType);
        if (length >= 0 && isAtomicStorage(pointee))
        {
            auto elementType = as<IRArrayType>(valueType)->getElementType();
            List<IRInst*> elements;
            for (IRIntegerValue i = 0; i < length; i++)
                elements.add(emitLoadFromStorage(elementType, builder.emitElementAddress(ptr, i)));
            return builder.emitMakeArray(valueType, elements.getCount(), elements.getBuffer());
        }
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
        auto vectorType = as<IRVectorType>(value->getDataType());
        if (vectorType && isAtomicStorage(pointee))
        {
            for (IRIntegerValue i = 0; i < getIntVal(vectorType->getElementCount()); i++)
                builder.emitAtomicStore(
                    builder.emitElementAddress(ptr, i),
                    builder.emitElementExtract(value, i),
                    relaxedOrder());
            return;
        }
        auto length = getUnrollableArrayLength(value->getDataType());
        if (length >= 0 && isAtomicStorage(pointee))
        {
            for (IRIntegerValue i = 0; i < length; i++)
                emitStoreToStorage(
                    builder.emitElementAddress(ptr, i),
                    builder.emitElementExtract(value, i));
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
        while (ptr && isAtomicAccessChainInst(ptr))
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
        auto atomicElement = makeAtomicStorageType(elementType, VectorRetyping::TwoOrFour);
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

    // Pointer to the 32-bit word `component` words past byte offset `byteOffset` of a byte-address
    // buffer that was retyped to `atomic<u32>` elements.
    IRInst* emitWordPtr(IRInst* buffer, IRInst* byteOffset, IRIntegerValue component)
    {
        auto offsetType = byteOffset->getDataType();
        IRInst* index = builder.emitDiv(offsetType, byteOffset, builder.getIntValue(offsetType, 4));
        if (component)
            index = builder.emitAdd(offsetType, index, builder.getIntValue(offsetType, component));
        return builder.emitRWStructuredBufferGetElementPtr(buffer, index);
    }

    IRInst* emitWordLoad(IRInst* buffer, IRType* valueType, IRInst* byteOffset)
    {
        auto vectorType = as<IRVectorType>(valueType);
        auto scalarType = vectorType ? vectorType->getElementType() : valueType;
        auto count = vectorType ? getIntVal(vectorType->getElementCount()) : 1;
        List<IRInst*> components;
        for (IRIntegerValue i = 0; i < count; i++)
        {
            IRInst* word = emitAtomicLoad(builder.getUIntType(), emitWordPtr(buffer, byteOffset, i));
            if (scalarType->getOp() != kIROp_UIntType)
                word = builder.emitBitCast(scalarType, word);
            components.add(word);
        }
        return vectorType ? builder.emitMakeVector(valueType, components) : components[0];
    }

    void emitWordStore(IRInst* buffer, IRInst* byteOffset, IRInst* value)
    {
        auto vectorType = as<IRVectorType>(value->getDataType());
        auto count = vectorType ? getIntVal(vectorType->getElementCount()) : 1;
        for (IRIntegerValue i = 0; i < count; i++)
        {
            IRInst* word = vectorType ? builder.emitElementExtract(value, i) : value;
            if (word->getDataType()->getOp() != kIROp_UIntType)
                word = builder.emitBitCast(builder.getUIntType(), word);
            builder.emitAtomicStore(emitWordPtr(buffer, byteOffset, i), word, relaxedOrder());
        }
    }

    // A byte-address buffer can only be retyped to `atomic<u32>` elements if every load and store
    // on it is a 32-bit scalar or vector that can be split into per-word atomic accesses.
    static bool canRetypeByteAddressBuffer(IRInst* buffer)
    {
        for (auto use = buffer->firstUse; use; use = use->nextUse)
        {
            auto user = use->getUser();
            if (use != user->getOperands())
                continue;
            switch (user->getOp())
            {
            case kIROp_ByteAddressBufferLoad:
                if (!isWordAccessType(user->getDataType()))
                    return false;
                break;
            case kIROp_ByteAddressBufferStore:
                if (!isWordAccessType(getByteAddressStoreValue(user)->getDataType()))
                    return false;
                break;
            default:
                break;
            }
        }
        return true;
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
                    // A plain (non-atomic) member of an atomic struct, such as a vector field,
                    // stays plain memory: nothing below it is retyped.
                    if (as<IRPtrTypeBase>(addr->getDataType()) && !isAtomicStorage(getPointee(addr)))
                        break;
                    if (auto ptrType = as<IRPtrTypeBase>(user->getDataType()))
                    {
                        auto vectors = user->getOp() == kIROp_FieldAddress ? VectorRetyping::None
                                                                            : VectorRetyping::Any;
                        if (auto atomicValueType =
                                makeAtomicStorageType(ptrType->getValueType(), vectors))
                            user->setFullType(builder.getPtrType(atomicValueType, ptrType));
                    }
                    fixUses(user);
                }
                break;
            case kIROp_SwizzledStore:
                if (use == user->getOperands() && isAtomicStorage(getPointee(addr)))
                {
                    auto swizzledStore = as<IRSwizzledStore>(user);
                    auto source = swizzledStore->getOperand(1);
                    bool scalarSource = !as<IRVectorType>(source->getDataType());
                    for (UInt i = 0; i < swizzledStore->getElementCount(); i++)
                    {
                        auto component = builder.emitElementAddress(
                            addr,
                            swizzledStore->getElementIndex(i));
                        auto value = scalarSource ? source : builder.emitElementExtract(source, i);
                        builder.emitAtomicStore(component, value, relaxedOrder());
                    }
                    user->removeAndDeallocate();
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
                if (use == user->getOperands() && isWordAccessType(user->getDataType()))
                {
                    auto value = emitWordLoad(addr, user->getDataType(), user->getOperand(1));
                    user->replaceUsesWith(value);
                    user->removeAndDeallocate();
                }
                break;
            case kIROp_ByteAddressBufferStore:
                if (use == user->getOperands() &&
                    isWordAccessType(getByteAddressStoreValue(user)->getDataType()))
                {
                    emitWordStore(addr, user->getOperand(1), getByteAddressStoreValue(user));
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
            if (as<IRByteAddressBufferTypeBase>(rootType) && !canRetypeByteAddressBuffer(root))
                return;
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
                auto valueType = getAtomicValueType(inst);
                if (valueType && !isAtomicLeafType(valueType))
                {
                    if (sink)
                        sink->diagnose(Diagnostics::WgslAtomicUnsupportedType{
                            .type = valueType,
                            .location = inst->sourceLoc});
                    continue;
                }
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

void legalizeWGSLAtomics(IRModule* module, DiagnosticSink* sink)
{
    WGSLAtomicsContext context(module, sink);
    context.process();
}
} // namespace Slang
