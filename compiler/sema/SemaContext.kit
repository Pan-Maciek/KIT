// The checker state a re-entrant body check saves and restores.

import kit.collection.*
import kit.core.*

// What was current when `BodyChecker.enterContext` started checking another body, initializer or default
// mid-expression (on-demand inference: ensureType, ensureReturnType, ensureChecked). `leaveContext` puts all of it
// back, so a new field that must survive re-entry is added here and in those two functions only.
class CheckContext(
    val suppress: Int,
    val typeEnv: HashMap<String, SemType>,
    val fnState: FnState?,
    val consumed: Expr?,
    val inlineRefs: ArrayList<Expr>,
    val intToDouble: Boolean,
    val enumArgsOf: ClassSym?,
    val enumArgsOrdinal: Int
)
