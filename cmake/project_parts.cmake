# The part images that `kit compile --project ... --out-dir DIR` wrote, in link
# order, as listed in DIR/plan.txt.
function(read_project_parts dir out_var)
  file(STRINGS "${dir}/plan.txt" parts REGEX "^part-kimg\t")
  list(TRANSFORM parts REPLACE "^part-kimg\t" "${dir}/")
  set(${out_var} "${parts}" PARENT_SCOPE)
endfunction()
