#!/usr/bin/env perl
# Deep pin for refcounted lexical containers: refs returned from subs and
# stored in other containers, blessed \@self / \%self objects, a container
# both referenced and captured by a closure, \my @a, refs to loop-body
# containers kept across iterations, string evals that read or reference
# a lexical, and DESTROY order for several containers captured by one
# closure (reverse of their first use in the closure body, as in perl).
use strict;
use warnings;

package G;
sub new { bless { n => $_[1] }, $_[0] }
sub DESTROY { print "  D$_[0]{n}\n" }
package Obj;
sub new { my @self = (G->new("in-obj")); return bless \@self, $_[0] }
sub DESTROY { print "  Obj::DESTROY\n" }
package HObj;
sub new { my %self = (g => G->new("in-hobj")); bless \%self, $_[0] }
sub DESTROY { print "  HObj::DESTROY\n" }

package main;
print "-- returned refs\n";
sub mkarr { my @a = (G->new("ret"), 2); return \@a }
sub mkhash { my %h = (g => G->new("hret")); return \%h }
my $r = mkarr(); print "  got ", scalar(@$r), "\n"; undef $r; print "  after undef\n";
my $h = mkhash(); print "  hash ", ref($h->{g}), "\n"; $h = undef; print "  after h\n";
print "-- stored in another container\n";
my %keep;
{ my @list = (G->new("kept")); $keep{l} = \@list; }
print "  kept=", scalar(@{ $keep{l} }), "\n";
delete $keep{l};
print "  deleted\n";
print "-- blessed self\n";
{ my $o = Obj->new; print "  obj made\n"; }
{ my $o = HObj->new; print "  hobj made\n"; }
print "-- ref and closure\n";
sub both { my @x = (G->new("both")); my $ref = \@x; my $c = sub { scalar(@$ref) + scalar(@x) }; return $c }
my $c = both(); print "  both=", $c->(), "\n"; undef $c; print "  both freed\n";
print "-- \\my\n";
my $mr = \my @fresh; push @$mr, 1, 2; print "  fresh=", scalar(@fresh), "\n";
print "-- loop rows\n";
my @refs;
for my $i (1 .. 2) { my @row = ($i, G->new("row$i")); push @refs, \@row }
print "  rows=", scalar(@refs), " ", $refs[1][0], "\n";
@refs = ();
print "  rows cleared\n";
print "-- string eval\n";
sub plain { my @a = (G->new("plain")); my $n = eval 'scalar @a'; print "  eval saw $n\n" }
plain();
sub viaeval { my @v = (G->new("viaeval")); my $ref = eval '\@v'; return $ref }
my $vr = viaeval(); print "  ref len ", scalar(@$vr), "\n"; undef $vr;
print "-- capture order\n";
sub mk1 { my %h = (g => G->new("h-first")); my @a = (G->new("a-second")); my $s = G->new("s-third");
          return sub { scalar(@a) . $h{g}{n} . $s->{n} } }
{ my $cl = mk1(); print "  ", $cl->(), "\n"; }
sub mk2 { my @a = (G->new("a1")); my %h = (g => G->new("h2")); my @b = (G->new("b3"));
          return sub { scalar(@a) + scalar(@b) + keys %h } }
{ my $cl = mk2(); print "  ", $cl->(), "\n"; }
print "-- end\n";
