// slang-ir-wgsl-infer-storage-texture-access.cpp

#include "slang-ir-wgsl-infer-storage-texture-access.h"

#include "slang/ast/slang-ast-modifier.h"
#include "slang/ir/slang-ir-insts.h"
#include "slang/ir/slang-ir-util.h"
#include "slang/ir/slang-ir.h"

namespace Slang
{
static bool isReadWriteStorageTextureType(IRType* type)
{
    auto texture = as<IRTextureTypeBase>(type);
    return texture && texture->getAccess() == SLANG_RESOURCE_ACCESS_READ_WRITE;
}

// The WGSL builtin a function lowers to, if its body is an `__intrinsic_asm`.
static UnownedStringSlice getIntrinsicAsm(IRFunc* func)
{
    for (auto block : func->getBlocks())
    {
        if (auto asmInst = as<IRGenericAsm>(block->getTerminator()))
            return asmInst->getAsm();
    }
    return UnownedStringSlice();
}

struct StorageTextureAccessContext
{
    IRModule* module;

    // Forward-walks every use of a storage texture value, collecting every value in the flow and
    // whether any use reads or writes it. Returns false if some use cannot be analyzed.
    bool collectFlow(IRInst* root, List<IRInst*>& outFlow, bool& outReads, bool& outWrites)
    {
        outReads = outWrites = false;
        HashSet<IRInst*> visited;
        List<IRInst*> workList;
        workList.add(root);
        visited.add(root);
        for (Index i = 0; i < workList.getCount(); i++)
        {
            auto value = workList[i];
            outFlow.add(value);
            for (auto use = value->firstUse; use; use = use->nextUse)
            {
                auto user = use->getUser();
                if (as<IRDecoration>(user))
                    continue;
                // From legalizeImageSubscript (swizzled/partial texel stores).
                if (auto imageStore = as<IRImageStore>(user))
                {
                    if (imageStore->getImage() != value)
                        return false;
                    outWrites = true;
                    continue;
                }
                if (auto imageLoad = as<IRImageLoad>(user))
                {
                    if (imageLoad->getImage() != value)
                        return false;
                    outReads = true;
                    continue;
                }
                if (auto call = as<IRCall>(user))
                {
                    auto callee = as<IRFunc>(call->getCallee());
                    if (!callee || call->getCalleeUse() == use)
                        return false;
                    UInt argIndex = (UInt)(use - call->getArgs());
                    auto asmText = getIntrinsicAsm(callee);
                    // GetDimensions lowers to a block, "$q{var dim = textureDimensions(...); ...}".
                    asmText = asmText.trim();
                    if (asmText.startsWith("$q"))
                        asmText = UnownedStringSlice(asmText.begin() + 2, asmText.end());
                    if (asmText.startsWith("{"))
                        asmText = UnownedStringSlice(asmText.begin() + 1, asmText.end()).trim();
                    if (asmText.startsWith("var dim = "))
                        asmText = UnownedStringSlice(asmText.begin() + 10, asmText.end());
                    if (asmText.getLength())
                    {
                        // `this` is $0 for texture member intrinsics.
                        if (asmText.startsWith("textureStore"))
                            outWrites = true;
                        else if (asmText.startsWith("textureLoad"))
                            outReads = true;
                        else if (!asmText.startsWith("textureDimensions") &&
                                 !asmText.startsWith("textureNumLayers") &&
                                 !asmText.startsWith("textureNumLevels"))
                            return false;
                        continue;
                    }
                    // A user function: follow the matching parameter.
                    UInt index = 0;
                    IRParam* param = nullptr;
                    for (auto p : callee->getParams())
                    {
                        if (index++ == argIndex)
                        {
                            param = p;
                            break;
                        }
                    }
                    if (!param || callee->getFirstBlock() == nullptr)
                        return false;
                    if (visited.add(param))
                        workList.add(param);
                    continue;
                }
                if (auto store = as<IRStore>(user))
                {
                    if (store->getVal() != value)
                        return false;
                    auto var = store->getPtr();
                    if (!as<IRVar>(var))
                        return false;
                    if (visited.add(var))
                        workList.add(var);
                    continue;
                }
                if (as<IRLoad>(user) && as<IRVar>(value))
                {
                    if (visited.add(user))
                        workList.add(user);
                    continue;
                }
                return false;
            }
        }
        return true;
    }

    IRType* getWriteOnlyType(IRBuilder& builder, IRType* type)
    {
        if (auto ptr = as<IRPtrTypeBase>(type))
        {
            auto value = getWriteOnlyType(builder, ptr->getValueType());
            return value == ptr->getValueType() ? type : builder.getPtrTypeWithAddressSpace(value, ptr);
        }
        auto texture = as<IRTextureTypeBase>(type);
        if (!texture)
            return type;
        ShortList<IRInst*> operands;
        for (UInt i = 0; i < texture->getOperandCount(); ++i)
            operands.add(texture->getOperand(i));
        auto oldAccess = texture->getAccessInst();
        operands[kCoreModule_TextureAccessParameterIndex] =
            builder.getIntValue(oldAccess->getDataType(), kCoreModule_ResourceAccessWriteOnly);
        return builder.getType(texture->getOp(), (UInt)operands.getCount(), operands.getArrayView().getBuffer());
    }

    void process()
    {
        List<IRGlobalParam*> roots;
        for (auto inst : module->getGlobalInsts())
        {
            auto param = as<IRGlobalParam>(inst);
            if (param && isReadWriteStorageTextureType(param->getDataType()))
                roots.add(param);
        }

        IRBuilder builder(module);
        builder.setInsertInto(module);
        HashSet<IRFunc*> funcsToFix;
        for (auto root : roots)
        {
            List<IRInst*> flow;
            bool reads, writes;
            if (!collectFlow(root, flow, reads, writes) || (reads && writes))
                continue;
            if (!writes)
            {
                // Read-only: Slang has no read-only storage texture type (read access means a
                // sampled texture), so mark the declarations for the emitter to write `read`.
                for (auto inst : flow)
                {
                    if (as<IRGlobalParam>(inst) || inst->getOp() == kIROp_Param)
                        builder.addMemoryQualifierSetDecoration(inst, MemoryQualifierSetModifier::Flags::kReadOnly);
                }
                continue;
            }
            for (auto inst : flow)
            {
                inst->setFullType(getWriteOnlyType(builder, inst->getFullType()));
                if (inst->getOp() == kIROp_Param)
                {
                    if (auto func = as<IRFunc>(inst->getParent()->getParent()))
                        funcsToFix.add(func);
                }
            }
        }
        for (auto func : funcsToFix)
            fixUpFuncType(func);
    }
};

void inferWGSLStorageTextureAccess(IRModule* module)
{
    StorageTextureAccessContext context;
    context.module = module;
    context.process();
}

} // namespace Slang
