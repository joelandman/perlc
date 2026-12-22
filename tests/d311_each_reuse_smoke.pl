#!/usr/bin/perl
# Regression for D311: `each %{...}` returned from a sub in LIST context must
# advance its per-hash iterator across repeated calls — even when the SAME sub
# was earlier called in SCALAR context on a short-lived anonymous hash whose
# pointer %many later reclaims. Without the refcount guard in perl_each_hash,
# the stale iterator entry made the while report EMPTY forever.
use strict;
use warnings;

sub nx { each %{ $_[0] } }

my %m = (a => 1, b => 2, c => 3);
my $k = nx({ key => 'val' });        # scalar-context call, anon hash freed
my @all;
while (my @kv = nx(\%m)) { push @all, "$kv[0]=$kv[1]" }
# sorted so the check is order-independent (perl randomizes each() order per
# process); the D311 signal is 3 pairs here vs an empty loop when broken.
print join(',', sort @all), "\n";
