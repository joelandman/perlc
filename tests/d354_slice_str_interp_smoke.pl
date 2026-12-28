# D354 smoke: a deref-form hash slice with a qw(...) key list inside a
# double-quoted string must interpolate the slice's values.  "@{$s->{st}}{qw(m
# n)}" gave perlc "" (the interpolation scanner's parseSubscriptGroup treated
# "qw(m n)" as ONE literal key, so the slice read one nonexistent key and
# stringified empty) vs perl's values.  Fixed: qw-LEADING hash-key content now
# goes through the lexer + parseExprListFromTokens, exactly like the named
# @h{qw(a b)} form already did.
#
# Perl REJECTS bareword keys in a string slice ("@h{m,n}" is a compile error,
# "Search pattern not terminated"), so no bareword-key case appears here — it
# cannot be byte-matched.  Every value printed is defined.
use strict;
use warnings;

my $s = {st => {m => 1, n => 2}};
my %h = (m => 1, n => 2);
my @keys = qw(m n);
my $k = "m";

# 1. the item: deref-form hash slice, qw keys
print "1 [@{$s->{st}}{qw(m n)}]\n";

# 2. named form (worked before, must keep working)
print "2 [@h{qw(m n)}]\n";

# 3. deref form, @array keys (worked before)
print "3 [@{$s->{st}}{@keys}]\n";

# 4. deref form, single $var key (worked before)
print "4 [@{$s->{st}}{$k}]\n";

# 5. qw keys among literal text
print "5 pre @{$s->{st}}{qw(m n)} post\n";

# 6. deref-form ARRAY slice (worked before — the [..] path)
my $ar = [7, 8];
print "6 [@{$ar}[0,1]]\n";