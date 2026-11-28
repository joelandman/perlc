#!/usr/bin/env perl
# Item 18: closed non-mutating `tr///r` / `s///r`. These return a NEW string
# and leave the operand untouched (the in-place, no /r, forms stay sequential).
# Smoke: small bounds, sequential path, byte-identical to real perl. No $1/$&
# used (opt_strat item 18).
use strict; use warnings;

my @in = qw(banana apple cherry);
my @tr = map { tr/a-z/A-Z/r } @in;
print "tr=@tr\n";                       # BANANA APPLE CHERRY
my @ss = map { s/a/X/r } @in;
print "ss=@ss\n";                       # bXnXXX cherry (cherry unchanged)
# the originals are NOT mutated by the /r copy
print "orig=@in\n";                     # banana apple cherry
# a no-match s///r returns the operand unchanged
my @nomatch = map { s/zzz/Q/r } @in;
print "nomatch=@nomatch\n";
print "done\n";
