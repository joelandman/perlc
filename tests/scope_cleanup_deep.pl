#!/usr/bin/env perl
# Deep pin for scope-exit cleanup: DESTROY order for lexicals left by
# last/next/redo (nested blocks, labelled loops, while loops), die through
# nested subs into eval (and nested evals, retry loops), and containers
# captured by closures (closure factories, nested closures, a closure
# dropped with undef, s///e and sort comparators that capture).
use strict;
use warnings;

package G;
sub new { bless { n => $_[1] }, $_[0] }
sub DESTROY { print "  D$_[0]{n}\n" }

package main;
print "-- next/last through nested blocks\n";
for my $i (1 .. 3) {
    my @a = (G->new("a$i"));
    { my %in = (g => G->new("in$i")); next if $i == 1; last if $i == 3; }
    print "  body $i\n";
}
print "-- labelled\n";
OUTER: for my $i (1 .. 2) {
    my %o = (g => G->new("o$i"));
    for my $j (1 .. 2) { my @x = (G->new("x$i$j")); next OUTER if $j == 1; }
}
print "-- redo\n";
my $r = 0;
for my $i (1 .. 2) { my %h = (g => G->new("r$i-$r")); $r++; redo if $r == 1; }
print "-- while\n";
my $w = 0;
while ($w < 3) { $w++; my @a = (G->new("w$w")); last if $w == 2 }
print "-- C-style for (the init lexical lives across next/last)\n";
for (my $c = 0; $c < 3; $c++) { my $g = G->new("c$c"); next if $c == 1; print "  c=$c\n" }
for (my $c = 0; $c < 3; $c++) { my @a = (G->new("cl$c")); last if $c == 1 }
print "-- die through subs\n";
sub inner { my $g = G->new("inner"); my %h = (g => G->new("inner-h")); die "boom\n" }
sub outer { my @a = (G->new("outer-a")); inner(); print "never\n" }
eval { my $e = G->new("eval"); outer(); };
print "  caught: $@";
print "-- die in a loop\n";
for my $i (1 .. 3) { eval { my @x = (G->new("loop$i")); die "x\n" if $i % 2; 1 }; print "  iter $i ", ($@ ? "died" : "ok"), "\n" }
print "-- retry\n";
my $tries = 0;
until (eval { $tries++; my $t = G->new("try$tries"); die "again\n" if $tries < 3; 1 }) { print "  retry\n" }
print "-- nested eval\n";
eval { eval { my $in = G->new("nested"); die "in\n" }; print "  inner caught\n"; my $o = G->new("after"); die "out\n" };
print "  outer caught: $@";
print "-- closures\n";
sub mk { my @a = (G->new("cap")); my %h = (k => G->new("caph")); return sub { scalar(@a) . $h{k}{n} } }
{ my $c = mk(); print "  call: ", $c->(), "\n"; print "  dropping\n"; }
sub nested_cl { my @list = (G->new("relay")); my $outer = sub { my $inner = sub { scalar @list }; $inner->() }; $outer->() }
print "  nested=", nested_cl(), "\n";
sub counter { my %seen = (obj => G->new("counter")); return sub { $seen{$_[0]}++; scalar keys %seen } }
my $cnt = counter();
$cnt->($_) for qw(a b a);
print "  seen=", $cnt->('c'), "\n";
undef $cnt;
print "  undef done\n";
my @rep = ('X', 'Y');
my $i = 0;
(my $t = 'a1b2') =~ s/\d/$rep[$i++]/ge;
print "  subst=$t\n";
sub srt { my %rank = (a => 2, b => 1); join ',', sort { $rank{$a} <=> $rank{$b} } keys %rank }
print "  sort=", srt(), "\n";
print "-- end\n";
