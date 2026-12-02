// slang-ir-wgsl-infer-depth-textures.cpp

#include "slang-ir-wgsl-infer-depth-textures.h"

#include "slang/ir/slang-ir-insts.h"
#include "slang/ir/slang-ir-util.h"
#include "slang/ir/slang-ir.h"
#include "core/slang-string.h"

namespace Slang
{
static bool isComparisonSampleFunc(IRFunc* func)
{
    for (auto block : func->getBlocks())
    {
        auto asmInst = as<IRGenericAsm>(block->getTerminator());
        if (!asmInst)
            continue;
        auto text = asmInst->getAsm();
        if (text.startsWith("textureSampleCompare") || text.startsWith("textureGatherCompare"))
            return true;
    }
    return false;
}

static IRFunc* getCalledFunc(IRCall* call)
{
    return as<IRFunc>(call->getCallee());
}

static IRGenericAsm* getIntrinsicAsm(IRFunc* func)
{
    for (auto block : func->getBlocks())
    {
        if (auto asmInst = as<IRGenericAsm>(block->getTerminator()))
            return asmInst;
    }
    return nullptr;
}

static bool isIntrinsicFunc(IRFunc* func)
{
    return getIntrinsicAsm(func) != nullptr;
}

struct DepthTextureInferenceContext
{
    IRModule* module;
    List<IRInst*> workList;
    HashSet<IRInst*> marked;

    void add(IRInst* inst)
    {
        if (inst && marked.add(inst))
            workList.add(inst);
    }

    // Retypes a texture type (or an array of / pointer to one) to its shadow flavor.
    IRType* getShadowType(IRBuilder& builder, IRType* type)
    {
        if (auto texture = as<IRTextureTypeBase>(type))
        {
            if (texture->isShadow())
                return type;
            ShortList<IRInst*> operands;
            for (UInt i = 0; i < texture->getOperandCount(); ++i)
                operands.add(texture->getOperand(i));
            auto oldShadow = texture->getIsShadowInst();
            operands[kCoreModule_TextureIsShadowParameterIndex] =
                builder.getIntValue(oldShadow->getDataType(), 1);
            return builder.getType(
                texture->getOp(),
                (UInt)operands.getCount(),
                operands.getArrayView().getBuffer());
        }
        if (auto array = as<IRArrayTypeBase>(type))
        {
            auto element = getShadowType(builder, array->getElementType());
            if (element == array->getElementType())
                return type;
            auto count = as<IRArrayType>(array) ? as<IRArrayType>(array)->getElementCount() : nullptr;
            return builder.getArrayTypeBase(array->getOp(), element, count, array->getArrayStride());
        }
        if (auto ptr = as<IRPtrTypeBase>(type))
        {
            auto value = getShadowType(builder, ptr->getValueType());
            if (value == ptr->getValueType())
                return type;
            return builder.getPtrTypeWithAddressSpace(value, ptr);
        }
        return type;
    }

    // Marks every value the texture flows into: arguments become the callee's parameter, stores
    // become the variable (and its loads).
    void propagateForward(IRInst* inst)
    {
        for (auto use = inst->firstUse; use; use = use->nextUse)
        {
            auto user = use->getUser();
            if (auto call = as<IRCall>(user))
            {
                auto callee = getCalledFunc(call);
                if (!callee || call->getCalleeUse() == use || !callee->getFirstBlock() ||
                    isIntrinsicFunc(callee))
                    continue;
                UInt argIndex = (UInt)(use - call->getArgs());
                UInt index = 0;
                for (auto param : callee->getParams())
                {
                    if (index++ == argIndex)
                    {
                        add(param);
                        break;
                    }
                }
            }
            else if (auto store = as<IRStore>(user))
            {
                if (store->getVal() == inst)
                    add(store->getPtr());
            }
            else if (as<IRLoad>(user) && as<IRVar>(inst))
            {
                add(user);
            }
        }
    }

    // Follows a texture value back to where it is declared, marking every value it flows through.
    void propagate(IRInst* inst)
    {
        propagateForward(inst);
        switch (inst->getOp())
        {
        case kIROp_Load:
            add(inst->getOperand(0));
            break;
        case kIROp_GetElement:
        case kIROp_GetElementPtr:
            add(inst->getOperand(0));
            break;
        case kIROp_Var:
            // Every value stored into a local texture variable must be retyped too.
            for (auto use = inst->firstUse; use; use = use->nextUse)
            {
                if (auto store = as<IRStore>(use->getUser()))
                {
                    if (store->getPtr() == inst)
                        add(store->getVal());
                }
            }
            break;
        case kIROp_Param:
            {
                // A function parameter: retype the matching argument at every call site.
                auto block = as<IRBlock>(inst->getParent());
                auto func = block ? as<IRFunc>(block->getParent()) : nullptr;
                if (!func || block != func->getFirstBlock())
                    break;
                UInt index = 0;
                for (auto param : func->getParams())
                {
                    if (param == inst)
                        break;
                    index++;
                }
                for (auto use = func->firstUse; use; use = use->nextUse)
                {
                    auto call = as<IRCall>(use->getUser());
                    if (call && call->getCalleeUse() == use && index < call->getArgCount())
                        add(call->getArg(index));
                }
            }
            break;
        default:
            break;
        }
    }

    void process()
    {
        // Seed with the texture operand ($0, i.e. `this`) of every comparison-sample call.
        for (auto globalInst : module->getGlobalInsts())
        {
            auto func = as<IRFunc>(globalInst);
            if (!func || !isComparisonSampleFunc(func))
                continue;
            for (auto use = func->firstUse; use; use = use->nextUse)
            {
                auto call = as<IRCall>(use->getUser());
                if (call && call->getCalleeUse() == use && call->getArgCount() > 0)
                    add(call->getArg(0));
            }
        }

        for (Index i = 0; i < workList.getCount(); i++)
            propagate(workList[i]);

        IRBuilder builder(module);
        builder.setInsertInto(module);
        HashSet<IRFunc*> funcsToFix;
        for (auto inst : workList)
        {
            auto oldType = inst->getFullType();
            auto newType = getShadowType(builder, oldType);
            if (newType == oldType)
                continue;
            inst->setFullType(newType);
            if (inst->getOp() == kIROp_Param)
            {
                if (auto func = as<IRFunc>(inst->getParent()->getParent()))
                    funcsToFix.add(func);
            }
        }
        for (auto func : funcsToFix)
            fixUpFuncType(func);

        adaptNonComparisonSampling(builder);
    }

    // A retyped texture may also be sampled without comparison (e.g. a PCSS blocker search on the
    // shadow map). On a depth texture `textureSampleLevel` takes an integer level; `$z` already
    // drops the `.x` that a scalar color texture needs.
    void adaptNonComparisonSampling(IRBuilder& builder)
    {
        Dictionary<IRFunc*, IRFunc*> adapted;
        List<IRCall*> calls;
        for (auto inst : workList)
        {
            for (auto use = inst->firstUse; use; use = use->nextUse)
            {
                auto call = as<IRCall>(use->getUser());
                if (call && call->getArgCount() > 0 && call->getArg(0) == inst)
                    calls.add(call);
            }
        }
        for (auto call : calls)
        {
            auto callee = getCalledFunc(call);
            auto asmInst = callee ? getIntrinsicAsm(callee) : nullptr;
            if (!asmInst)
                continue;
            String text = asmInst->getAsm();
            if (!text.startsWith("textureSampleLevel("))
                continue;
            IRFunc* replacement = nullptr;
            if (!adapted.tryGetValue(callee, replacement))
            {
                Index levelPos = text.indexOf(UnownedStringSlice(", $3"));
                if (levelPos < 0)
                    continue;
                StringBuilder sampleBuilder;
                sampleBuilder << text.subString(0, levelPos) << ", i32($3)"
                              << text.subString(levelPos + 4, text.getLength() - levelPos - 4);
                String sample = sampleBuilder.produceString();
                // A depth sample is a scalar f32; a color texture of vector texels expects a vector.
                if (sample.endsWith("$z"))
                    sample = sample.subString(0, sample.getLength() - 2);
                StringBuilder sb;
                if (auto vectorType = as<IRVectorType>(call->getDataType()))
                    sb << "vec" << getIntVal(vectorType->getElementCount()) << "<f32>(" << sample << ")";
                else
                    sb << sample;
                builder.setInsertBefore(callee);
                replacement = builder.createFunc();
                replacement->setFullType(callee->getFullType());
                builder.setInsertInto(replacement);
                builder.emitBlock();
                for (auto param : callee->getParams())
                    builder.emitParam(param->getFullType());
                IRInst* asmText = builder.getStringValue(sb.produceString().getUnownedSlice());
                builder.emitIntrinsicInst(nullptr, kIROp_GenericAsm, 1, &asmText);
                adapted[callee] = replacement;
            }
            call->setOperand(0, replacement);
        }
    }
};

void inferWGSLDepthTextures(IRModule* module)
{
    DepthTextureInferenceContext context;
    context.module = module;
    context.process();
}

} // namespace Slang
