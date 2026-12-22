#!/usr/bin/perl
# Deep regression for D311: `each %{...}` returned from a sub in LIST context
# must advance its per-hash iterator across repeated calls, and must not be
# corrupted by an earlier scalar-context call on a short-lived anonymous hash
# whose address a later named hash reclaims. The refcount guard in
# perl_each_hash keeps each iterator keyed to the live hash, not a reused
# pointer.
use strict;
use warnings;

sub nx { each %{ $_[0] } }

my @out;

# 1. The exact bug: a scalar-context call on a short-lived anon hash, then a
#    list-context while on a named hash whose address the anon freed. Without
#    the fix the while reports EMPTY forever.
my %m = (a => 1, b => 2, c => 3);
my $junk = nx({ transient => 9 });        # anon freed right after
my @seen;
while (my @kv = nx(\%m)) { push @seen, "$kv[0]=$kv[1]" }
push @out, "while=" . join(',', sort @seen);

# 2. Two named hashes interleaved in while loops — each keeps its own state, and
#    re-entering a named hash starts a fresh iteration (named hashes are stable).
my %x = (p => 1, q => 2);
my %y = (r => 3, s => 4, t => 5);
my @xseen;  while (my @kv = nx(\%x)) { push @xseen, $kv[0] }
my @yseen;  while (my @kv = nx(\%y)) { push @yseen, $kv[0] }
my @xseen2; while (my @kv = nx(\%x)) { push @xseen2, $kv[0] }   # fresh pass
push @out, "x=" . join(',', sort @xseen) . '/' . join(',', sort @xseen2);
push @out, "y=" . join(',', sort @yseen);

# 3. scalar-context each: returns the key, one per call, advancing.
my %z = (one => 1, two => 2);
my @keys;
for (1 .. 2) { my $kk = nx(\%z); push @keys, $kk }
push @out, "scalar=" . join(',', sort @keys);

# 4. anon hash passed by reference, looped to exhaustion (terminates empty).
my %temp = (u => 1, v => 2, w => 3);
my @deep;
while (my @kv = nx(\%temp)) { push @deep, "$kv[0]=$kv[1]" }
push @out, "temp=" . join(',', sort @deep);

# 5. a second anon-reuse cycle: anon freed, then a NAMED hash reuses the slot.
my $a1 = nx({ z => 0, y => 0 });        # anon, scalar
my %reuse = (aa => 1, bb => 2);
my @rseen;
while (my @kv = nx(\%reuse)) { push @rseen, "$kv[0]=$kv[1]" }
push @out, "reuse=" . join(',', sort @rseen);

print "$_\n" for @out;
