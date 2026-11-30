# D215 (1c): the value of a `do { BLOCK }` in scalar position is the block's
# last value. When the trailing statement is print / say / printf, the block's
# value is that call's return value, which is 1 on success (matching real
# Perl). Before the fix, a trailing print/say/printf was captured as the
# block value incorrectly.

use v5.10;

my $p = do { print "abc" };
my $s = do { say "xyz" };
my $pr = do { printf "%d", 7 };

print "print_val=[$p]\n";   # 1
print "say_val=[$s]\n";     # 1
print "printf_val=[$pr]\n"; # 1
