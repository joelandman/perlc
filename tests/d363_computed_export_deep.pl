use strict; use warnings;
# D363 deep: a computed @EXPORT built from several arrays — including the
# &-sigil export style Autom4te::General uses — imports all of their contents.
BEGIN { unshift @INC, 'tests/lib'; }
use D363::Mod;
use D363::Mod2;
print foo() . "-" . bar() . "-" . baz(), "\n";
print one() + two() + three(), "\n";