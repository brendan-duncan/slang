// slang-ir-wgsl-infer-storage-texture-access.cpp

#include "slang-ir-wgsl-infer-storage-texture-access.h"

#include "slang/ast/slang-ast-modifier.h"
#include "slang/ir/slang-ir-insts.h"
#include "slang/ir/slang-ir-util.h"
#include "slang/ir/slang-ir.h"

namespace Slang
{
// Overview. HLSL `RWTexture*` globals become WGSL `texture_storage_*` types, whose access mode
// (`read`, `write`, `read_write`) must be spelled out, and `read_write` is only legal for a few
// formats. This pass finds each `read_write` storage-texture global, follows its flow through
// function parameters, local variables and stores (`collectFlow`), and:
//   * if the flow is only written, retypes it to write-only;
//   * if it is only read, marks it with a read-only memory qualifier, which the WGSL emitter
//     turns into `read` access (see `WGSLSourceEmitter::noteReadOnlyStorageTexture`);
//   * otherwise (both read and written, or a use that cannot be analyzed, or a function
//     parameter that also receives a texture from outside the flow) leaves it `read_write`.
//     Leaving it is the conservative direction: the emitter then diagnoses a format that does not
//     support `read_write` instead of this pass guessing wrong.
// Roots whose flows meet (two textures passed to one parameter) are classified together.
//
// Reads and writes are recognised from `ImageLoad`/`ImageStore` and from the WGSL spelling of the
// texture-member intrinsics' `__intrinsic_asm` text in `hlsl.meta.slang` (`textureLoad`,
// `textureStore`, and the `GetDimensions` queries, including the `$q{var dim = ...` block they
// are wrapped in). An intrinsic whose text is not recognised makes the flow unanalyzable, which
// is safe; but a change that makes a read or write look like a query would misclassify the
// texture, so keep those spellings in sync with this file.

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
    // whether any use reads or writes it. Returns false if some use cannot be analyzed; in that
    // case `outFlow`, `outReads` and `outWrites` are only partially filled and the caller must
    // treat the texture as `read_write`.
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

    // Whether every call of the function that owns `param` passes a value from `group` for it.
    // Otherwise retyping the parameter would make it disagree with an argument outside the group.
    static bool areAllArgumentsInGroup(IRParam* param, const HashSet<IRInst*>& group)
    {
        auto func = as<IRFunc>(param->getParent() ? param->getParent()->getParent() : nullptr);
        if (!func)
            return false;
        UInt paramIndex = 0;
        for (auto p : func->getParams())
        {
            if (p == param)
                break;
            paramIndex++;
        }
        for (auto use = func->firstUse; use; use = use->nextUse)
        {
            auto user = use->getUser();
            if (as<IRDecoration>(user))
                continue;
            auto call = as<IRCall>(user);
            if (!call || call->getCalleeUse() != use || paramIndex >= call->getArgCount())
                return false;
            if (!group.contains(call->getArg(paramIndex)))
                return false;
        }
        return true;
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

        // Collect each root's flow. Roots whose flows meet (two textures passed to the same
        // function parameter) must get the same access, so they are merged into one group and
        // classified together.
        struct Flow
        {
            List<IRInst*> insts;
            bool analyzable = false;
            bool reads = false;
            bool writes = false;
        };
        List<Flow> flows;
        List<Index> groupOf;
        Dictionary<IRInst*, Index> flowOfInst;
        auto findGroup = [&](Index i)
        {
            while (groupOf[i] != i)
                i = groupOf[i] = groupOf[groupOf[i]];
            return i;
        };
        for (auto root : roots)
        {
            Flow flow;
            flow.analyzable = collectFlow(root, flow.insts, flow.reads, flow.writes);
            const Index index = flows.getCount();
            groupOf.add(index);
            for (auto inst : flow.insts)
            {
                if (auto other = flowOfInst.tryGetValue(inst))
                    groupOf[findGroup(index)] = findGroup(*other);
                else
                    flowOfInst.add(inst, index);
            }
            flows.add(_Move(flow));
        }

        // Merge each group into the flow of its representative root, in root order so the
        // output does not depend on hashing.
        List<Flow> groups;
        groups.setCount(flows.getCount());
        for (Index i = 0; i < flows.getCount(); i++)
            groups[i].analyzable = true;
        for (Index i = 0; i < flows.getCount(); i++)
        {
            auto& group = groups[findGroup(i)];
            group.analyzable = group.analyzable && flows[i].analyzable;
            group.reads = group.reads || flows[i].reads;
            group.writes = group.writes || flows[i].writes;
            for (auto inst : flows[i].insts)
                group.insts.add(inst);
        }

        IRBuilder builder(module);
        builder.setInsertInto(module);
        HashSet<IRFunc*> funcsToFix;
        for (auto& group : groups)
        {
            if (group.insts.getCount() == 0 || !group.analyzable || (group.reads && group.writes))
                continue;
            HashSet<IRInst*> members;
            List<IRInst*> orderedMembers;
            for (auto inst : group.insts)
            {
                if (members.add(inst))
                    orderedMembers.add(inst);
            }
            bool closed = true;
            for (auto inst : group.insts)
            {
                if (auto param = as<IRParam>(inst))
                    closed = closed && areAllArgumentsInGroup(param, members);
            }
            if (!closed)
                continue;

            if (!group.writes)
            {
                // Read-only: Slang has no read-only storage texture type (read access means a
                // sampled texture), so mark the declarations for the emitter to write `read`.
                for (auto inst : orderedMembers)
                {
                    if (as<IRGlobalParam>(inst) || inst->getOp() == kIROp_Param)
                        builder.addMemoryQualifierSetDecoration(inst, MemoryQualifierSetModifier::Flags::kReadOnly);
                }
                continue;
            }
            for (auto inst : orderedMembers)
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
