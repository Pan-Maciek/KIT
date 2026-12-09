#include "front/types.h"

namespace kit::front {

std::string Type::name() const {
  switch (kind_) {
    case TypeKind::Error: return "<error>";
    case TypeKind::Nothing: return "Nothing";
    case TypeKind::Unit: return "Unit";
    case TypeKind::Int: return "Int";
    case TypeKind::Long: return "Long";
    case TypeKind::Double: return "Double";
    case TypeKind::Boolean: return "Boolean";
    case TypeKind::Range: return elem_ && elem_->is(TypeKind::Long) ? "LongRange" : "IntRange";
  }
  return "?";
}

TypeContext::TypeContext()
    : error_(make(TypeKind::Error)),
      nothing_(make(TypeKind::Nothing)),
      unit_(make(TypeKind::Unit)),
      int_t_(make(TypeKind::Int)),
      long_t_(make(TypeKind::Long)),
      double_t_(make(TypeKind::Double)),
      bool_t_(make(TypeKind::Boolean)) {}

const Type* TypeContext::make(TypeKind k, const Type* elem) {
  types_.push_back(Type(k, elem));
  return &types_.back();
}

const Type* TypeContext::range_of(const Type* elem) {
  for (const Type& t : types_)
    if (t.kind_ == TypeKind::Range && t.elem_ == elem) return &t;
  return make(TypeKind::Range, elem);
}

}  // namespace kit::front
