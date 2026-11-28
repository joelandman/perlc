#!/usr/bin/env perl
# Item 17 deep: large map { /pat/ } over a generated list takes perlc's
# pool-parallel list-concat (bound 13005 >= PERLC_AUTOPAR_MIN) and MUST stay
# byte-identical to the sequential computation real perl performs. No $1/$&
# is read, so the captures keep their list-concat fan-out.
use strict; use warnings;

# generate a deterministic list: letters plus a digit every few elements
my @words;
for my $i (0..13004) {
    my $w = chr(97 + ($i % 26));
    $w .= ($i % 5 == 0) ? ($i % 10) : '';   # occasionally append a digit
    push @words, $w;
}
my @bare  = map { /a/ }  @words;
my @cap   = map { /(a)/ } @words;
my @dig   = map { /(\d)/ } @words;

print "bare=", scalar(@bare), "\n";
print "cap=",  scalar(@cap),  "\n";
print "dig=",  scalar(@dig),  "\n";
# spot-check a few positions (chunk-boundary sensitive) — all indices are
# within the arrays' lengths so perl emits no "uninitialized value" warnings.
print "b0=$bare[0] b100=$bare[100] b400=$bare[400]\n";
print "c0=$cap[0] c123=$cap[123] c499=$cap[499]\n";
print "d0=$dig[0] d500=$dig[500] d2000=$dig[2000]\n";
print "done\n";
