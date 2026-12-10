#include "front/types.h"

#include "front/sema.h"

namespace kit::front {

std::string Type::name() const {
  std::string n;
  switch (kind_) {
    case TypeKind::Error: return "<error>";
    case TypeKind::Nothing: return "Nothing";
    case TypeKind::Unit: return "Unit";
    case TypeKind::Null: return "Nothing?";
    case TypeKind::Int: n = "Int"; break;
    case TypeKind::Long: n = "Long"; break;
    case TypeKind::Double: n = "Double"; break;
    case TypeKind::Boolean: n = "Boolean"; break;
    case TypeKind::Byte: n = "Byte"; break;
    case TypeKind::Char: n = "Char"; break;
    case TypeKind::String: n = "String"; break;
    case TypeKind::Range:
      return elem_ && elem_->is(TypeKind::Long) ? "LongRange"
           : elem_ && elem_->is(TypeKind::Char) ? "CharRange"
                                                : "IntRange";
    case TypeKind::Class: n = cls_ ? cls_->pretty_name() : "?"; break;
    case TypeKind::Array:
      if (elem_->is_primitive_kind() && !elem_->nullable()) n = elem_->name() + "Array";
      else n = "Array<" + elem_->name() + ">";
      break;
  }
  if (nullable_) n += '?';
  return n;
}

TypeContext::TypeContext()
    : error_(intern(TypeKind::Error)),
      nothing_(intern(TypeKind::Nothing)),
      unit_(intern(TypeKind::Unit)),
      int_t_(intern(TypeKind::Int)),
      long_t_(intern(TypeKind::Long)),
      double_t_(intern(TypeKind::Double)),
      bool_t_(intern(TypeKind::Boolean)),
      byte_t_(intern(TypeKind::Byte)),
      char_t_(intern(TypeKind::Char)),
      string_t_(intern(TypeKind::String)),
      null_t_(intern(TypeKind::Null, nullptr, nullptr, true)) {}

const Type* TypeContext::intern(TypeKind k, const Type* elem, const ClassSym* cls, bool nullable) {
  for (const Type& t : types_)
    if (t.kind_ == k && t.elem_ == elem && t.cls_ == cls && t.nullable_ == nullable) return &t;
  types_.push_back(Type(k, elem, cls, nullable));
  return &types_.back();
}

const Type* TypeContext::range_of(const Type* elem) { return intern(TypeKind::Range, elem); }
const Type* TypeContext::class_type(const ClassSym* cls) { return intern(TypeKind::Class, nullptr, cls); }
const Type* TypeContext::array_of(const Type* elem) { return intern(TypeKind::Array, elem); }

const Type* TypeContext::nullable(const Type* t) {
  switch (t->kind()) {
    case TypeKind::Error:
    case TypeKind::Nothing:
    case TypeKind::Unit:
    case TypeKind::Null:
    case TypeKind::Range: return t;
    default: return intern(t->kind_, t->elem_, t->cls_, true);
  }
}

const Type* TypeContext::non_null(const Type* t) {
  if (!t->nullable_ || t->is(TypeKind::Null)) return t;
  return intern(t->kind_, t->elem_, t->cls_, false);
}

}  // namespace kit::front
