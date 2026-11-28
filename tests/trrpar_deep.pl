#!/usr/bin/env perl
# Item 18 deep: large non-mutating tr///r / s///r maps take perlc's pool-parallel
# path (bound 13005 >= PERLC_AUTOPAR_MIN) and MUST stay byte-identical to the
# sequential computation real perl performs.
use strict; use warnings;

my @in;
for my $i (0..13004) {
    push @in, (chr(97 + ($i % 26)) x 3);   # three lowercase letters
}
my @tr = map { tr/a-z/A-Z/r } @in;         # uppercase each
my @ss = map { s/a/Q/r } @in;              # replace any 'a' with Q (copy)
print "tr0=$tr[0] tr100=$tr[100] tr12999=$tr[12999]\n";
print "ss0=$ss[0] ss7777=$ss[7777] ss13004=$ss[13004]\n";
# originals are untouched by the /r copies
print "in0=$in[0] in5000=$in[5000] in12345=$in[12345]\n";
print "done\n";
