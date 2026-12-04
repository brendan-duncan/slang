// slang-ir-split-struct-vars.h
#pragma once

namespace Slang
{
struct IRGlobalValueWithCode;

/// Splits local `var`s of struct type into one `var` per field (scalar replacement of aggregates).
///
/// `constructSSA` cannot promote a struct `var` that is written one field at a time, so a value
/// stored to a field before a branch is not known after the branch joins, and a test of that field
/// is not folded. Each field `var` produced here is promoted on its own instead.
///
/// A `var` is split only if every use is a whole-value `load`, a whole-value `store` into it, or
/// the base of a `FieldAddress`, and at least one field address is used for something other than
/// a load (which `constructSSA` already handles). Field `var`s of struct type are split in turn.
///
/// Returns true if any `var` was split.
bool splitStructVars(IRGlobalValueWithCode* func);

} // namespace Slang
