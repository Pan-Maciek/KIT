// The hidden class of a tuple shape:
//   class __tuple.x.y<T0, T1>(val x: T0, val y: T1) : Tuple {
//       operator fun equals(other: ...): Boolean = x == other.x && y == other.y
//       override fun hashCode(): ULong = hashOf(x) * 31uL + hashOf(y)
//   }

import kit.collection.*
import kit.core.*

internal fun tupleClassDecl(shape: TupleShape): ClassDecl {
    val loc = shape.loc
    val name = shape.className()
    val typeParams = ArrayList<TypeParam>()
    val typeArgs = ArrayList<TypeNode>()
    val params = ArrayList<CtorParam>()
    for (i in 0 until shape.fields.size()) {
        typeParams.add(TypeParam("T$i", loc, null))
        val t = TypeNode("T$i", loc, ArrayList<TypeNode>(), false)
        typeArgs.add(t)
        params.add(CtorParam(CtorParamKind.Val, false, shape.fields[i], loc, t))
    }
    var equal: Expr? = null
    var hash: Expr? = null
    for (f in shape.fields) {
        // Through `this`: a field may have any name, `other` included.
        val theirs = MemberExpr(loc, NameExpr(loc, "__other"), f, loc, false)
        val same = BinaryExpr(loc, BinaryOp.Eq, MemberExpr(loc, ThisExpr(loc), f, loc, false), theirs)
        val eq = equal
        equal = if (eq == null) same else BinaryExpr(loc, BinaryOp.AndAnd, eq, same)
        val args = ArrayList<Expr>()
        args.add(MemberExpr(loc, ThisExpr(loc), f, loc, false))
        val of = CallExpr(loc, "hashOf", ArrayList<TypeNode>(), args)
        val h = hash
        hash = if (h == null) of else BinaryExpr(loc, BinaryOp.Add,
            BinaryExpr(loc, BinaryOp.Mul, h, IntLitExpr(loc, 31L, false, true, true)), of)
    }
    val otherParams = ArrayList<ParamDecl>()
    otherParams.add(ParamDecl("__other", loc, TypeNode(name, loc, typeArgs, false)))
    val equalsFn = FunDecl("__equals", loc, ArrayList<TypeParam>(), otherParams,
        TypeNode("Boolean", loc, ArrayList<TypeNode>(), false), equal, true,
        false, false, false, false, false, "")
    equalsFn.isOperator = true
    val hashFn = FunDecl("hashCode", loc, ArrayList<TypeParam>(), ArrayList<ParamDecl>(),
        TypeNode("ULong", loc, ArrayList<TypeNode>(), false), hash, true,
        false, false, false, true, false, "")
    val members = ArrayList<ClassMember>()
    members.add(ClassMember(ClassMemberKind.Method, null, null, equalsFn))
    members.add(ClassMember(ClassMemberKind.Method, null, null, hashFn))
    val supertypes = ArrayList<SuperTypeEntry>()
    supertypes.add(SuperTypeEntry("kit.core.Tuple", loc, ArrayList<TypeNode>(), false, ArrayList<Expr>()))
    val decl = ClassDecl(name, loc, typeParams, false, false, false,
        params, supertypes, ArrayList<EnumEntryDecl>(), members)
    decl.tuple = shape
    return decl
}
