#include "slang-ir-lower-dynamic-resource-heap.h"

#include "compiler-core/slang-artifact-associated-impl.h"
#include "slang/ir/slang-ir-util.h"
#include "slang/layout-and-binding/slang-type-layout.h"
#include "slang/slang-capability.h"
#include "slang/slang-rich-diagnostics.h"
#include "slang/slang-target-program.h"

namespace Slang
{

/// Get the bindless descriptor set/space index from the program layout.
/// This index was allocated during layout generation (before DCE),
/// ensuring consistency with reflection data.
UInt getBindlessSpaceIndex(TargetProgram* targetProgram)
{
    SLANG_RELEASE_ASSERT(targetProgram);
    auto programLayout = targetProgram->getExistingLayout();
    SLANG_RELEASE_ASSERT(programLayout);

    // Do not fall back to the requested option here; only layout knows the
    // bindless space that was actually reserved after conflict resolution.
    SLANG_RELEASE_ASSERT(programLayout->bindlessSpaceIndex >= 0);

    return (UInt)programLayout->bindlessSpaceIndex;
}

IRVarLayout* createResourceHeapVarLayoutWithSpaceAndBinding(
    IRBuilder& builder,
    IRInst* param,
    UInt spaceIndex,
    UInt bindingIndex)
{
    SLANG_UNUSED(param);
    IRTypeLayout::Builder typeLayoutBuilder(&builder);
    typeLayoutBuilder.addResourceUsage(
        LayoutResourceKind::DescriptorTableSlot,
        LayoutSize::infinite());
    auto typeLayout = typeLayoutBuilder.build();
    IRVarLayout::Builder varLayoutBuilder(&builder, typeLayout);
    varLayoutBuilder.findOrAddResourceInfo(LayoutResourceKind::RegisterSpace)->offset = spaceIndex;
    varLayoutBuilder.findOrAddResourceInfo(LayoutResourceKind::DescriptorTableSlot)->offset =
        bindingIndex;
    return varLayoutBuilder.build();
}

// On Metal each descriptor heap is one buffer of 8-byte entries (argument buffers tier 2): a
// texture's or sampler's `gpuResourceID`, or a buffer's `gpuAddress`. MSL gives every buffer index
// to one parameter, so both heaps are declared as `StructuredBuffer<uint64_t>` and each typed heap
// `T[]` reads its element through a pointer cast to `T`, as SPIRV-Cross's `spvDescriptorArray`
// does.
static void lowerDynamicResourceHeapForMetal(
    IRModule* module,
    TargetProgram* targetProgram,
    List<IRInst*> const& workList)
{
    auto programLayout = targetProgram->getExistingLayout();
    SLANG_RELEASE_ASSERT(programLayout);
    SLANG_RELEASE_ASSERT(programLayout->metalResourceHeapBufferIndex >= 0);
    SLANG_RELEASE_ASSERT(programLayout->metalSamplerHeapBufferIndex >= 0);

    IRBuilder builder(module);
    IRInst* heapParams[2] = {};
    auto getHeapParam = [&](bool isSampler) -> IRInst*
    {
        auto& param = heapParams[isSampler ? 1 : 0];
        if (param)
            return param;
        builder.setInsertBefore(workList[0]);
        IRInst* typeOperands[2] = {
            builder.getUInt64Type(),
            builder.getType(kIROp_DefaultBufferLayoutType)};
        auto bufferType = builder.getType(kIROp_HLSLStructuredBufferType, 2, typeOperands);
        param = builder.createGlobalParam(bufferType);

        IRTypeLayout::Builder typeLayoutBuilder(&builder);
        typeLayoutBuilder.addResourceUsage(LayoutResourceKind::MetalBuffer, LayoutSize(1));
        IRVarLayout::Builder varLayoutBuilder(&builder, typeLayoutBuilder.build());
        varLayoutBuilder.findOrAddResourceInfo(LayoutResourceKind::MetalBuffer)->offset =
            (UInt)(isSampler ? programLayout->metalSamplerHeapBufferIndex
                             : programLayout->metalResourceHeapBufferIndex);
        builder.addLayoutDecoration(param, varLayoutBuilder.build());
        builder.addNameHintDecoration(
            param,
            isSampler ? toSlice("__slang_sampler_heap") : toSlice("__slang_resource_heap"));
        return param;
    };

    for (auto heap : workList)
    {
        auto elementType = as<IRArrayTypeBase>(heap->getDataType())->getElementType();
        auto heapParam = getHeapParam(as<IRSamplerStateTypeBase>(elementType) != nullptr);
        auto elementPtrType =
            builder.getPtrType(elementType, AccessQualifier::Read, AddressSpace::Global, nullptr);

        traverseUses(
            heap,
            [&](IRUse* use)
            {
                auto user = use->getUser();
                // `__metalLoadDescriptorFromHeap` only indexes the heap.
                if (user->getOp() != kIROp_GetElement && user->getOp() != kIROp_GetElementPtr)
                    SLANG_UNEXPECTED("Metal descriptor heap used other than by indexing");
                builder.setInsertBefore(user);
                auto entryPtr =
                    builder.emitRWStructuredBufferGetElementPtr(heapParam, user->getOperand(1));
                IRInst* castArgs[] = {entryPtr};
                auto elementPtr =
                    builder.emitIntrinsicInst(elementPtrType, kIROp_PtrCast, 1, castArgs);
                IRInst* replacement =
                    user->getOp() == kIROp_GetElement ? builder.emitLoad(elementPtr) : elementPtr;
                user->replaceUsesWith(replacement);
                user->removeAndDeallocate();
            });
        heap->removeAndDeallocate();
    }
}

void lowerDynamicResourceHeap(IRModule* module, TargetProgram* targetProgram, DiagnosticSink* sink)
{
    List<IRInst*> workList;
    for (auto globalInst : module->getGlobalInsts())
    {
        if (globalInst->getOp() == kIROp_GetDynamicResourceHeap)
        {
            workList.add(globalInst);
        }
    }

    if (workList.getCount() == 0)
        return;

    // If there are GetDynamicResourceHeap instructions, verify that the target
    // supports descriptor_handle capability.
    {
        auto targetCaps = targetProgram->getTargetReq()->getTargetCaps();
        if (targetCaps.atLeastOneSetImpliedInOther(CapabilitySet(
                CapabilityName::descriptor_handle)) != CapabilitySet::ImpliesReturnFlags::Implied)
        {
            sink->diagnose(Diagnostics::TargetDoesNotSupportDescriptorHandle{});
            return;
        }
    }

    if (isMetalTarget(targetProgram->getTargetReq()))
    {
        lowerDynamicResourceHeapForMetal(module, targetProgram, workList);
        return;
    }

    auto bindlessSpaceIndex = getBindlessSpaceIndex(targetProgram);

    for (auto inst : workList)
    {
        auto arrayType = as<IRArrayTypeBase>(inst->getDataType());
        IRBuilder builder(inst);
        builder.setInsertBefore(inst);

        auto bindingIndex = (UInt)as<IRIntLit>(inst->getOperand(0))->getValue();

        auto param = builder.createGlobalParam(arrayType);
        auto varLayout = createResourceHeapVarLayoutWithSpaceAndBinding(
            builder,
            param,
            bindlessSpaceIndex,
            bindingIndex);
        builder.addLayoutDecoration(param, varLayout);
        builder.addNameHintDecoration(param, toSlice("__slang_resource_heap"));
        inst->replaceUsesWith(param);
    }
}

void lowerUntypedResourceHandleToUInt(IRModule* module)
{
    // Collect the casts and the type ops in a single walk before mutating, so replacing/removing
    // insts does not invalidate the traversal.
    List<IRInst*> castsToForward;
    List<IRInst*> typesToRewrite;

    List<IRInst*> workList;
    workList.add(module->getModuleInst());
    while (workList.getCount())
    {
        auto inst = workList.getLast();
        workList.removeLast();
        for (auto child : inst->getChildren())
            workList.add(child);

        switch (inst->getOp())
        {
        case kIROp_CastUIntToUntypedResourceHandle:
        case kIROp_CastUntypedResourceHandleToUInt:
        case kIROp_CastUIntToUntypedSamplerHandle:
        case kIROp_CastUntypedSamplerHandleToUInt:
            castsToForward.add(inst);
            break;
        case kIROp_UntypedResourceHandleType:
        case kIROp_UntypedSamplerHandleType:
            typesToRewrite.add(inst);
            break;
        default:
            break;
        }
    }

    // Forward the casts first: after the type rewrite below both operand and result are `uint`, so
    // each cast is an identity that just passes its heap index through.
    for (auto cast : castsToForward)
    {
        cast->replaceUsesWith(cast->getOperand(0));
        cast->removeAndDeallocate();
    }

    // Rewrite the untyped handle types to the canonical `uint`, so no untyped handle reaches emit.
    if (typesToRewrite.getCount())
    {
        IRBuilder builder(module);
        auto uintType = builder.getUIntType();
        for (auto type : typesToRewrite)
        {
            type->replaceUsesWith(uintType);
            type->removeAndDeallocate();
        }
    }
}

} // namespace Slang
