# D352: a hash/array slice READ over an undef base must autovivify the base
# chain the way real perl does.  @{$o->{x}}{qw(a b)} over an undef $o->{x}
# creates $o->{x} as a HASH ref (a later `exists` is true; the slice KEYS
# themselves are NOT created), two levels deep autovivify both, and an array
# slice autovivifies into an ARRAY.  perlc resolved the base as a plain read
# (emitExpr + perl_deref_hash/array, which hand back a throwaway container
# for undef), so the slice read from nothing and left no trace.  D346b fixed
# only the WRITE direction; this is the read direction (value reads in every
# context plus foreach/map/grep iteration).  Fixed by routing the slice base
# through emitAutovivContainer, which walks the chain autovivifying each
# missing level into the container the next step needs.
#
# NOTE: the 2-level slice WRITE (@{$q->{c}{d}}{k} = v) is a separate, still
# open divergence and is deliberately not exercised here.  No undef value is
# ever stringified (perl would warn, and the harness diffs stdout+stderr).
use strict;
use warnings;

# 1. one level: base autovivifies into a HASH, keys do not
my $o = {};
my @v = @{$o->{x}}{qw(a b)};
print "1a vals: ", join(",", map { defined $_ ? $_ : "U" } @v), "\n";
print "1b exists o->{x}: ", (exists $o->{x} ? "yes" : "no"), "\n";
print "1c ref o->{x}: ", (ref($o->{x}) || "none"), "\n";
print "1d exists o->{x}{a}: ", (exists $o->{x}{a} ? "yes" : "no"), "\n";

# 2. two levels: both autovivify
my $q = {};
my @w = @{$q->{c}{d}}{qw(k1 k2)};
print "2a vals: ", join(",", map { defined $_ ? $_ : "U" } @w), "\n";
print "2b exists q->{c}: ", (exists $q->{c} ? "yes" : "no"), "\n";
print "2c exists q->{c}{d}: ", (exists $q->{c}{d} ? "yes" : "no"), "\n";

# 3. an ARRAY slice autovivifies the base into an ARRAY
my $r = {};
my @as = @{$r->{w}}[0, 1];
print "3a vals: ", join(",", map { defined $_ ? $_ : "U" } @as), "\n";
print "3b ref r->{w}: ", (ref($r->{w}) || "none"), "\n";

# 4. a plain scalar read does NOT autovivify (the slice is what does)
my $p = {};
my $sv = $p->{z};
print "4a val: ", (defined $sv ? $sv : "U"), " exists p->{z}: ", (exists $p->{z} ? "yes" : "no"), "\n";

# 5. an existing base: values read, missing keys NOT created, no side effects
my $t = {e => {p => 7, q => 8}};
my @y = @{$t->{e}}{qw(p q miss)};
print "5a vals: ", join(",", map { defined $_ ? $_ : "U" } @y), "\n";
print "5b exists t->{e}{miss}: ", (exists $t->{e}{miss} ? "yes" : "no"), "\n";