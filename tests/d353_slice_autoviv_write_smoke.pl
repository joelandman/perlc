# D353 smoke: slice-WRITE autovivification over undef bases.  Real perl
# autovivifies the base (and every intermediate level of a chain) into the
# container a slice writes into: @{$o->{x}}{k} = ... over undef $o->{x} creates
# it, and @{$q->{c}{d}}{k} = ... creates BOTH $q->{c} and $q->{c}{d}.  perlc's
# D346b idiom autovivified only the FINAL level (a multi-level chain wrote into
# a throwaway), and the array-slice write path had NO autovivification at all.
# Fixed by routing both write paths through emitSliceWriteAutoviv: container
# roots walk the full chain (emitAutovivContainerRO), ScalarVar/DerefScalar roots
# use the cell helper, which autovivifies the SCALAR itself (perl does for
# @{$p}{k} = ... / @{$p}[i] = ... over undef $p).
#
# Every value printed is defined (an undef would warn under perl and not under
# perlc, and the harness diffs stdout+stderr).  The defined-NON-REF base case
# is deliberately not tested: perl DIES there ("Not a HASH reference"), so it
# cannot be byte-matched; perlc stays lenient and non-destructive (the value
# survives, the write is dropped) — see the handoff doc.
use strict;
use warnings;

# 1. hash slice write, two-level undef base (the item)
my $q = {};
@{$q->{c}{d}}{qw(k)} = (1);
print "1 vals=", $q->{c}{d}{k},
      " exists c=", (exists $q->{c} ? "y" : "n"),
      " exists c{d}=", (exists $q->{c}{d} ? "y" : "n"), "\n";

# 2. hash slice write, one level (the D346b shape — must keep working)
my $o = {};
@{$o->{st}}{qw(m n)} = (10, 20);
print "2 vals=", $o->{st}{m}, ",", $o->{st}{n}, "\n";

# 3. array slice write, undef base (the path that had no autoviv at all)
my $r = {};
@{$r->{x}}[0, 1] = (1, 2);
print "3 ref=", (ref($r->{x}) || "none"),
      " vals=", $r->{x}[0], ",", $r->{x}[1], "\n";

# 4. hash slice write, undef ScalarVar root (perl autovivifies the scalar)
my $p;
@{$p}{k} = (3);
print "4 ref=", (ref($p) || "none"), " val=", $p->{k}, "\n";

# 5. array slice write, undef ScalarVar root
my $s;
@{$s}[0] = (9);
print "5 ref=", (ref($s) || "none"), " val=", $s->[0], "\n";