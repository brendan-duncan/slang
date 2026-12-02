#ifndef SLANG_IR_VK_INVERT_Y_H
#define SLANG_IR_VK_INVERT_Y_H

namespace Slang
{
struct IRModule;
void invertYOfPositionOutput(IRModule* module);
void rcpWOfPositionInput(IRModule* module);

/// WGSL: rcp the w of the fragment `position` builtin entry-point parameter (D3D SV_Position.w).
void rcpWOfPositionInputWGSL(IRModule* module);
} // namespace Slang

#endif
