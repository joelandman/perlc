use strict; use warnings;
# D358: a BEGIN-block @INC dir given as an env-or-literal expression
# (`my $dir = $ENV{'X'} || 'literal'; unshift @INC, $dir;`) is resolved by the
# compile-time BEGIN scan, so the following `use` finds the module. The env
# var is unset, so it falls back to the literal 'tests/lib'.
BEGIN {
    my $dir = $ENV{'D358_NEVER_SET'} || 'tests/lib';
    unshift @INC, $dir;
}
use D358::Mod;
print D358::Mod::hello(), "\n";