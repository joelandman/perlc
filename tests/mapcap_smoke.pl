#!/usr/bin/env perl
# Item 17: `map { /pat/ }` list-concat of captures. A list-context match yields
# the capture list — (1) on a match, empty on a miss; a captured match yields
# the captured text. Smoke: small bounds run the sequential path and stay
# byte-identical to real perl. These files deliberately never read $1/$& so the
# eligible matches keep their list-concat fan-out (opt_strat item 17).
use strict; use warnings;

my @words = qw(cat dog ant bee fly apple 42star star66 nothreex);
my @bare  = map { /a/ }  @words;      # (1) where there's an 'a', () otherwise
print "bare=@bare\n";
my @cap   = map { /(a)/ } @words;     # literal 'a' capture
print "cap=@cap\n";
my @dig   = map { /(\d)/ } @words;    # first digit, none on a miss
print "dig=@dig\n";
print "barecount=", scalar(@bare), "\n";
print "capcount=", scalar(@cap),   "\n";
print "digcount=",   scalar(@dig),  "\n";
print "done\n";
