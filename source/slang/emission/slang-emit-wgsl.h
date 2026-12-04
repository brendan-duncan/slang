#pragma once

#include "slang-emit-c-like.h"
#include "slang-extension-tracker.h"

namespace Slang
{

class WGSLSourceEmitter : public CLikeSourceEmitter
{
public:
    explicit WGSLSourceEmitter(const Desc& desc);

    virtual bool isResourceTypeBindless(IRType* type) SLANG_OVERRIDE
    {
        SLANG_UNUSED(type);
        return true;
    }
    virtual void emitParameterGroupImpl(IRGlobalParam* varDecl, IRUniformParameterGroupType* type)
        SLANG_OVERRIDE;
    virtual void emitEntryPointAttributesImpl(
        IRFunc* irFunc,
        IREntryPointDecoration* entryPointDecor) SLANG_OVERRIDE;
    virtual void emitSimpleTypeImpl(IRType* type) SLANG_OVERRIDE;
    virtual void emitVectorTypeNameImpl(IRType* elementType, IRIntegerValue elementCount)
        SLANG_OVERRIDE;
    virtual void emitFuncHeaderImpl(IRFunc* func) SLANG_OVERRIDE;
    virtual void emitSimpleValueImpl(IRInst* inst) SLANG_OVERRIDE;
    // Emits a runtime NaN/infinity for a bitcast of a constant non-finite bit pattern to f32.
    bool tryEmitNonFiniteFloatBits(IRType* floatType, IRInst* bits);

    virtual bool tryEmitInstExprImpl(IRInst* inst, const EmitOpInfo& inOuterPrec) SLANG_OVERRIDE;
    virtual bool tryEmitInstStmtImpl(IRInst* inst) SLANG_OVERRIDE;
    virtual void emitTempModifiers(IRInst* temp) SLANG_OVERRIDE;
    virtual void emitSwitchCaseSelectorsImpl(const SwitchRegion::Case* currentCase, bool isDefault)
        SLANG_OVERRIDE;

    // Prefer WGSL's native `loop` spelling for structured unconditional loops.
    virtual char const* getUnconditionalLoopHeader() SLANG_OVERRIDE { return "loop"; }

    // WGSL doesn't support fall-through in switch statements
    virtual bool supportsSwitchFallThrough() SLANG_OVERRIDE { return false; }

    // WGSL cases never fall through, so the trailing break that only exits the switch is
    // redundant; omit it (older naga rejects `break` outside a loop). Early breaks are kept.
    virtual bool shouldEmitSwitchCaseTerminatingBreak() SLANG_OVERRIDE { return false; }

    virtual void emitSimpleTypeAndDeclaratorImpl(IRType* type, DeclaratorInfo* declarator)
        SLANG_OVERRIDE;
    virtual void emitVarKeywordImpl(IRType* type, IRInst* varDecl) SLANG_OVERRIDE;
    virtual void emitDeclaratorImpl(DeclaratorInfo* declarator) SLANG_OVERRIDE;
    virtual void emitOperandImpl(IRInst* operand, EmitOpInfo const& outerPrec) SLANG_OVERRIDE;
    virtual void emitStructDeclarationSeparatorImpl() SLANG_OVERRIDE;
    virtual void emitLayoutQualifiersImpl(IRVarLayout* layout) SLANG_OVERRIDE;
    virtual void emitSimpleFuncParamImpl(IRParam* param) SLANG_OVERRIDE;
    virtual void emitParamTypeImpl(IRType* type, const String& name) SLANG_OVERRIDE;
    virtual void _emitType(IRType* type, DeclaratorInfo* declarator) SLANG_OVERRIDE;
    virtual void emitFrontMatterImpl(TargetRequest* targetReq) SLANG_OVERRIDE;
    virtual void emitSemanticsPrefixImpl(IRInst* inst) SLANG_OVERRIDE;
    virtual void emitStructFieldAttributes(
        IRStructType* structType,
        IRStructField* field,
        bool allowOffsetLayout) SLANG_OVERRIDE;
    virtual void emitCallArg(IRInst* inst) SLANG_OVERRIDE;
    virtual void emitInterpolationModifiersImpl(
        IRInst* varInst,
        IRType* valueType,
        IRVarLayout* layout) SLANG_OVERRIDE;

    virtual void emitIntrinsicCallExprImpl(
        IRCall* inst,
        UnownedStringSlice intrinsicDefinition,
        IRInst* intrinsicInst,
        EmitOpInfo const& inOuterPrec) SLANG_OVERRIDE;
    virtual void emitGlobalParamDefaultVal(IRGlobalParam* varDecl) SLANG_OVERRIDE;

    virtual void emitRequireExtension(IRRequireTargetExtension* inst) SLANG_OVERRIDE;

    virtual void handleRequiredCapabilitiesImpl(IRInst* inst) SLANG_OVERRIDE;

    void emit(const AddressSpace addressSpace);

    virtual bool shouldFoldInstIntoUseSites(IRInst* inst) SLANG_OVERRIDE;

    virtual RefObject* getExtensionTracker() SLANG_OVERRIDE { return m_extensionTracker; }

private:
    bool maybeEmitSystemSemantic(IRInst* inst);

    // Emit the matrix type with 'rowCountWGSL' WGSL-rows and 'colCountWGSL' WGSL-columns
    void emitMatrixType(
        IRType* const elementType,
        const IRIntegerValue& rowCountWGSL,
        const IRIntegerValue& colCountWGSL);

    const char* getWgslImageFormat(IRTextureTypeBase* type);

    void _requireExtension(const UnownedStringSlice& name);

    bool m_f16ExtensionEnabled = false;

    // With `-wgsl-half-alias`, the name `half` is written as, and whether it was written.
    String m_halfAlias;
    bool m_halfAliasUsed = false;

    /// Write `half`: the alias name with `-wgsl-half-alias`, else `f16` (enabling the extension).
    void emitHalfTypeName();

    // Set when a push-constant buffer is emitted as `var<immediate>`.
    bool m_requiresImmediateAddressSpace = false;

    RefPtr<ShaderExtensionTracker> m_extensionTracker;
private:
    // True when `inst` is the key of a field of a struct that is an entry-point input or output.
    // Only these may carry WGSL IO attributes (@location, @builtin, @interpolate); an internal
    // struct that merely reuses a varying declaration (e.g. Shader Graph's unpacked `Varyings`)
    // must not, or Tint rejects duplicate locations and @interpolate without @location.
    //
    // The set of keys is collected on the first query and never invalidated, so no struct or
    // entry point may be created or retyped during emission.
    bool isEntryPointIOStructKey(IRInst* inst);
    bool m_entryPointIOKeysCollected = false;
    HashSet<IRInst*> m_entryPointIOStructKeys;

    // True when WGSL's natural layout places `field` at `fieldOffset`, so no @align is needed.
    bool isFieldAtNaturalWGSLOffset(IRStructType* structType, IRStructField* field, uint32_t fieldOffset);

    // Protocol between the declaration emitters and `emitSimpleTypeImpl`: set (and reset, for a
    // declaration that is not a storage texture) by `noteReadOnlyStorageTexture` when a global,
    // variable or parameter declaration is a never-written RWTexture (see
    // inferWGSLStorageTextureAccess, which records that as a read-only memory qualifier). The
    // next storage texture type emitted for that same declaration is given `read` access, and
    // consuming it clears the flag. A texture type must therefore not be emitted between the
    // `note` call and the declaration's own type.
    bool m_readOnlyStorageTexture = false;
    void noteReadOnlyStorageTexture(IRInst* varDecl);
};

} // namespace Slang
