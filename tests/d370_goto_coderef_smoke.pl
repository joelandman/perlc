# D370 smoke: `goto &$var` — goto through a scalar code reference.
# Before this fix the `&$var` target was mis-parsed (the `$` sigil was taken
# as the sub name), so the target sub was never called; and `goto` in
# expression context (a comma-expression operand) was a hard parse error.
# Module/Load.pm's load() relies on `goto &$import`. Both are fixed.
sub target { my @a = @_; return "target:@a\n"; }
sub wrap { my $ref = \&target; goto &$ref; }
print wrap("x", "y");