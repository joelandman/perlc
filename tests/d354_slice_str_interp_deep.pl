# D354 deep: deref-form hash-slice string interpolation beyond the smoke shape —
# qw with alternate delimiters, qw mixed with a $var key, a nested deref base,
# a single-key qw, a slice on a hash ref held in a scalar, two slices in one
# string, and string values.  The fix (qw-leading hash-key content goes through
# the lexer + parseExprListFromTokens, like the named @h{qw(...)} form) is
# exercised through every one of these.
#
# EXCLUDED: a comma-separated qw (`{qw(m,n)}`) — perl warns there ("Possible
# attempt to separate words with commas" + "Use of uninitialized value in
# join") and yields "", and perlc does not emit those warnings (a pre-existing
# warning-coverage gap, not this fix), so it cannot be byte-matched.  Also
# excluded: BAREWORD keys (`{m,n}`) — perl rejects those as a compile error.
# Every value printed here is defined and warning-free under both.
use strict;
use warnings;

my $s = {st => {m => 1, n => 2}};
my $k = "m";
my $obj = {a => {b => {x => 10, y => 20}}};
my $ref = {p => 1, q => 2};
my $sv  = {d => {name => "widget", tag => "abc"}};

# 1. qw with a [ delimiter
print "1 [@{$s->{st}}{qw[m n]}]\n";

# 2. qw with a ! delimiter
print "2 [@{$s->{st}}{qw!m n!}]\n";

# 3. qw mixed with a $var key
print "3 [@{$s->{st}}{qw(m n), $k}]\n";

# 4. nested deref base (@{EXPR} where EXPR is a chain)
print "4 [@{$obj->{a}{b}}{qw(x y)}]\n";

# 5. single-key qw
print "5 [@{$s->{st}}{qw(m)}]\n";

# 6. slice on a hash ref held in a scalar
print "6 [@{$ref}{qw(p q)}]\n";

# 7. two slices in one string
print "7 [@{$s->{st}}{qw(m n)}-@{$s->{st}}{qw(n m)}]\n";

# 8. string values
print "8 [@{$sv->{d}}{qw(name tag)}]\n";