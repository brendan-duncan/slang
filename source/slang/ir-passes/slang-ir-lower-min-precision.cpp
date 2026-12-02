// slang-ir-lower-min-precision.cpp

#include "slang-ir-lower-min-precision.h"

#include "slang/ir/slang-ir-insts.h"
#include "slang/ir/slang-ir.h"

namespace Slang
{
void lowerMinPrecisionTypes(IRModule* module)
{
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
