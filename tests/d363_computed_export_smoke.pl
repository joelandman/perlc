use strict; use warnings;
# D363 smoke: a module's computed `@EXPORT = (@a, @b)` (an array combination,
# not a plain qw) must import those arrays' contents. Autom4te::General does
# exactly this (`@EXPORT = (@export_vars, @export_subs, ...)`); before the fix
# its exports (shell_quote etc.) were undefined after `use`.
BEGIN { unshift @INC, 'tests/lib'; }
use D363::Mod;
print foo() . "," . bar() . "," . baz(), "\n";