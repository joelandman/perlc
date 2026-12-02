#!/usr/bin/env perl
# Lexicals are freed when their scope is left, however it is left: fall
# through, last/next, die into an eval, or a closure that held them dying.
# Objects in them run DESTROY at the same points as in perl.
use strict;
use warnings;

package G;
sub new { bless { n => $_[1] }, $_[0] }
sub DESTROY { print "  D$_[0]{n}\n" }

package main;
for my $i (1 .. 2) { my %h = (g => G->new("next$i")); next if $i == 1; print "body $i\n" }
for my $i (1 .. 2) { my @a = (G->new("last$i")); last if $i == 1; print "never\n" }
eval { my @a = (G->new("die")); die "x\n" };
print "caught $@";
sub mk { my @a = (G->new("captured")); return sub { scalar @a } }
{ my $c = mk(); print "closure says ", $c->(), "\n"; }
print "done\n";
