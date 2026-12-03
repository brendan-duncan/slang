// slang-ir-wgsl-infer-depth-textures.cpp

#include "slang-ir-wgsl-infer-depth-textures.h"

#include "slang/ir/slang-ir-insts.h"
#include "slang/slang-rich-diagnostics.h"
#include "slang/ir/slang-ir-util.h"
#include "slang/ir/slang-ir.h"
#include "core/slang-string.h"

namespace Slang
{
// Overview. The seeds are the texture arguments of calls to comparison-sampling intrinsics.
// "Flows" is the transitive closure, in both directions, of: a call argument and the callee's
// parameter (and the callee's parameter and every call site's argument); a value stored into a
// variable and that variable; a variable and its loads; and an element (pointer) and the array
// it is taken from. Every value in that closure is retyped to the shadow flavor of its type, on
// the assumption that WGSL would otherwise see one resource used as both `texture_2d` and
// `texture_depth_2d`, which it cannot express: a texture that reaches a comparison sample must
// be a depth texture everywhere it is used.
//
// Retyping a connected component also changes its non-comparison uses (and a callee parameter
// shared with a color texture at another call site changes with it). Those uses are repaired by
// `adaptNonComparisonUses`, which rewrites the WGSL text of the few intrinsics that have a depth
// form; operations with none (`textureSampleBias`, `textureSampleGrad`) are diagnosed (55219).
//
// The intrinsics are recognised, and adapted, by the spelling of their `__intrinsic_asm` text in
// `hlsl.meta.slang` (the prefix of the builtin name, the `$3` level slot and the `$z` suffix).
// Editing those strings without updating this file silently disables the pass or produces
// invalid WGSL, so keep the two in sync. Only the sample forms listed in
// `adaptIntrinsicForDepthTexture` are handled; any other asm text is left untouched.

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
    // The values whose type changed from a non-depth to a depth texture. A texture declared as a
    // depth texture already has depth-texture intrinsics, so its uses are left alone.
    List<IRInst*> retyped;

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

    // Forward step: marks every value the texture flows into. Arguments become the callee's
    // parameter, stores become the variable (and its loads).
    void propagateToConsumers(IRInst* inst)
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

    // Marks everything `inst` is connected to: forward through its consumers (see
    // `propagateToConsumers`) and backward to where it comes from (loads, elements, the values
    // stored into a variable, the call-site arguments of a parameter). Each value is queued at
    // most once, via `marked`, which is what makes the worklist terminate.
    void propagateBothDirections(IRInst* inst)
    {
        propagateToConsumers(inst);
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

    void process(DiagnosticSink* sink)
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
            propagateBothDirections(workList[i]);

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
            retyped.add(inst);
            if (inst->getOp() == kIROp_Param)
            {
                if (auto func = as<IRFunc>(inst->getParent()->getParent()))
                    funcsToFix.add(func);
            }
        }
        for (auto func : funcsToFix)
            fixUpFuncType(func);

        adaptNonComparisonUses(builder, sink);
    }

    // Rewrite the WGSL builtin call in `text` (an `__intrinsic_asm` from hlsl.meta.slang) for a
    // texture that has become a depth texture. Returns an empty string if the call needs no change,
    // and sets `outUnsupported` if WGSL has no depth-texture form of it.
    static String adaptIntrinsicForDepthTexture(
        const String& text,
        IRType* resultType,
        bool& outUnsupported)
    {
        outUnsupported = false;
        String call = text;
        bool returnsDepth = false;
        if (text.startsWith("textureSampleLevel("))
        {
            // The level of a depth sample is an integer.
            Index levelPos = text.indexOf(UnownedStringSlice(", $3"));
            if (levelPos < 0)
                return String();
            StringBuilder sb;
            sb << text.subString(0, levelPos) << ", i32($3)"
               << text.subString(levelPos + 4, text.getLength() - levelPos - 4);
            call = sb.produceString();
            returnsDepth = true;
        }
        else if (text.startsWith("textureSample(") || text.startsWith("textureLoad("))
        {
            returnsDepth = true;
        }
        else if (text.startsWith("textureGather($"))
        {
            // The color form takes the component first (`textureGather($3, $0, ...)`); the depth
            // form has no component and gathers the depth.
            Index comma = text.indexOf(',');
            Index textureArg = text.indexOf(UnownedStringSlice("$0"));
            if (comma < 0 || textureArg < 0 || textureArg < comma)
                return String();
            call = String("textureGather(") +
                   String(text.getUnownedSlice().tail(comma + 1).trimStart());
        }
        else if (text.startsWith("textureSampleBias(") || text.startsWith("textureSampleGrad("))
        {
            outUnsupported = true;
            return String();
        }
        else
        {
            return String();
        }

        if (!returnsDepth)
            return call;
        // A depth sample is a scalar f32. `$z` only reshapes a color texel, so drop it, and
        // splat the depth for a caller that expects a vector, as a depth texture read through a
        // color view would.
        if (call.endsWith("$z"))
            call = call.subString(0, call.getLength() - 2);
        if (auto vectorType = as<IRVectorType>(resultType))
        {
            StringBuilder sb;
            sb << "vec" << getIntVal(vectorType->getElementCount()) << "<f32>(" << call << ")";
            return sb.produceString();
        }
        return call;
    }

    // A retyped texture may also be used without comparison (e.g. a PCSS blocker search samples
    // the shadow map). Point each such call at a copy of its intrinsic rewritten for a depth
    // texture, or report the operations WGSL does not support on one.
    void adaptNonComparisonUses(IRBuilder& builder, DiagnosticSink* sink)
    {
        Dictionary<IRFunc*, IRFunc*> adapted;
        List<IRCall*> calls;
        for (auto inst : retyped)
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
            IRFunc* replacement = nullptr;
            if (!adapted.tryGetValue(callee, replacement))
            {
                bool unsupported = false;
                String text = asmInst->getAsm();
                String newText = adaptIntrinsicForDepthTexture(text, call->getDataType(), unsupported);
                if (unsupported && sink)
                {
                    Index paren = text.indexOf('(');
                    sink->diagnose(Diagnostics::WgslDepthTextureUnsupportedOperation{
                        .operation = paren > 0 ? String(text.subString(0, paren)) : text,
                        .location = call->sourceLoc});
                }
                if (newText.getLength() == 0)
                {
                    adapted[callee] = nullptr;
                    continue;
                }
                builder.setInsertBefore(callee);
                replacement = builder.createFunc();
                replacement->setFullType(callee->getFullType());
                builder.setInsertInto(replacement);
                builder.emitBlock();
                for (auto param : callee->getParams())
                    builder.emitParam(param->getFullType());
                IRInst* asmText = builder.getStringValue(newText.getUnownedSlice());
                builder.emitIntrinsicInst(nullptr, kIROp_GenericAsm, 1, &asmText);
                adapted[callee] = replacement;
            }
            if (replacement)
                call->setOperand(0, replacement);
        }
    }
};

void inferWGSLDepthTextures(IRModule* module, DiagnosticSink* sink)
{
    DepthTextureInferenceContext context;
    context.module = module;
    context.process(sink);
}

} // namespace Slang
