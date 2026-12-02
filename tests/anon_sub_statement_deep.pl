#!/usr/bin/env perl
# Deep pin: anonymous subs in statement position — a sub's last
# statement (plain, with a prototype, with a signature), called at once
# with ->(), nested factories, a code ref returned through if/else arms,
# and named subs (`sub NAME`, forward declarations,
# a call before the definition) — a forward declaration used to
# shadow the definition and return nothing.
use strict;
use warnings;
use feature 'signatures';
no warnings 'experimental::signatures';

my @out;
sub mk_adder { my $n = shift; sub { $n + shift } }
push @out, 'adder=' . mk_adder(3)->(4);
sub mk_sig { my $m = shift; sub ($x) { $x * $m } }
push @out, 'sig=' . mk_sig(6)->(7);
sub immediate { my $v = 5; sub { $v * 2 }->() }
push @out, 'imm=' . immediate();
sub factory { my $base = shift; sub { my $inc = shift; sub { $base + $inc + shift } } }
push @out, 'nested=' . factory(1)->(2)->(3);
sub pick { my $k = shift; if ($k) { sub { 'yes' } } else { sub { 'no' } } }
push @out, 'pick=' . pick(1)->() . pick(0)->();
sub forward;
sub forward { 'fwd' }
push @out, forward();
sub defined_later;
push @out, 'early=' . defined_later(2, 3);
sub defined_later { $_[0] * $_[1] }
push @out, 'late=' . defined_later(4, 5);
print "$_\n" for @out;
