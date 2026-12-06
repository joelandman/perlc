# D307 deep: BEGIN glob-installed subs in packages, constant prototypes
# (no arguments), list positions, hash keys stay strings, code refs.
use strict; use warnings;
BEGIN { *LEVEL = sub () { 3 } }
BEGIN { *TWICE = sub { 2 * ($_[0] || 0) } }
sub real { 7 }
BEGIN { *ALIAS = \&real }
my @l = (LEVEL, LEVEL + 1, LEVEL - 1, LEVEL * 2);
print "@l\n";
print "gt\n" if LEVEL > 2;
print "lt\n" if LEVEL < 2;
my %h = (LEVEL => 'key', x => LEVEL);
print join(",", map { "$_=$h{$_}" } sort keys %h), "\n";
print $h{LEVEL}, "\n";
print TWICE(5), " ", ALIAS(), " ", ALIAS, "\n";
print LEVEL ? "true\n" : "false\n";
my $s = "v" . LEVEL;
print "$s\n";
print defined &LEVEL ? "def\n" : "undef\n";

package Pkg;
BEGIN { *DEBUG = sub () {0} unless defined &DEBUG }
BEGIN { *VERBOSE = sub () {1} }
sub run {
    my @out;
    DEBUG > 4 and push @out, "d4";
    DEBUG and push @out, "d";
    VERBOSE and push @out, "v";
    push @out, "v2" if VERBOSE > 0;
    push @out, DEBUG, VERBOSE;
    return join(",", @out);
}
package main;
print Pkg::run(), "\n";
print Pkg::DEBUG(), Pkg::VERBOSE(), "\n";
