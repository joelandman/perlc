#!/usr/bin/env perl
# An anonymous `sub { ... }` at statement start is an expression: as a
# sub's last statement it is the return value.
use strict;
use warnings;

sub mk_adder { my $n = shift; sub { $n + shift } }
my $add = mk_adder(3);
print "add=", $add->(4), "\n";
sub immediate { my $v = 5; sub { $v * 2 }->() }
print "imm=", immediate(), "\n";
