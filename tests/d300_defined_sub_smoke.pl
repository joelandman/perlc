# D300: `defined &Pkg::name` for a name imported into Pkg, `exists &NAME`,
# and `defined &{EXPR}` / `defined &$name`, which test a sub without
# calling it.
use strict;
use warnings;
use lib 'tests/lib';

package P;
use E::IfList qw(alpha);
use List::Util qw(max);

package main;
sub here { print "here was called\n"; 1 }
sub later;
my $name = "here";
print "qualified import: ", (defined &P::alpha ? 1 : 0), "\n";
print "not imported:     ", (defined &P::beta ? 1 : 0), "\n";
print "native import:    ", (defined &P::max ? 1 : 0), "\n";
print "call through ref: ", (\&P::alpha)->(), "\n";
print "can:              ", (P->can('alpha') ? 1 : 0), "\n";
print "by name:          ", (defined &{"main::here"} ? 1 : 0), "\n";
print "by scalar:        ", (defined &$name ? 1 : 0), "\n";
print "exists declared:  ", (exists &later ? 1 : 0), " defined: ", (defined &later ? 1 : 0), "\n";
