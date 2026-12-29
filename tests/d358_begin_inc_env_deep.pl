use strict; use warnings;
# D358 deep: the // (defined-or) variant of the env-or-literal @INC dir, plus
# module calls through the resolved include path.
BEGIN {
    my $dir = $ENV{'D358_NEVER_SET'} // 'tests/lib';
    unshift @INC, $dir;
}
use D358::Mod;
print D358::Mod::hello(), "\n";
print D358::Mod::twice(21), "\n";
# a second BEGIN block using || still resolves
BEGIN {
    my $d2 = $ENV{'D358_ALSO_UNSET'} || 'tests/lib';
    unshift @INC, $d2;
}
print D358::Mod::twice(8), "\n";