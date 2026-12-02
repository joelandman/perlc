#!/usr/bin/env perl
# Deep pin: subs defined by a constant string eval inside a sub — closing
# over scalars, arrays and hashes, several subs sharing the same lexicals,
# mutation through the sub, calls by bareword and by symbolic code ref,
# a self-contained eval-defined sub, redefinition by a second eval, and an
# object kept alive by the eval-defined closure.
use strict;
use warnings;

package G;
sub new { bless { n => $_[1] }, $_[0] }
sub DESTROY { print "  D$_[0]{n}\n" }

package main;
sub defsub {
    my @keep = (1, 2, 3);
    my %cfg  = (k => 'v');
    eval 'sub show_keep { scalar(@keep) . $cfg{k} } sub bump_keep { push @keep, 9; scalar @keep }';
}
defsub();
print "show=", show_keep(), "\n";
print "bump=", bump_keep(), " show=", show_keep(), "\n";
{ no strict 'refs'; my $f = \&{"show_keep"}; print "byref=", $f->(), "\n"; }
sub counter_gen { my $c = 0; eval 'sub next_id { ++$c }'; }
counter_gen();
print "ids=", next_id(), next_id(), next_id(), "\n";
sub plain_def { eval 'sub self_contained { my $x = shift; $x * 10 }'; }
plain_def();
print "sc=", self_contained(4), "\n";
sub set_greeting { my $g = shift; eval 'no warnings "redefine"; sub greet { "$g, $_[0]" }'; }
set_greeting('hello');
print greet('world'), "\n";
set_greeting('hi');
print greet('there'), "\n";
sub keeper { my $obj = { n => 'held' }; eval 'sub held_name { $obj->{n} }'; }
keeper();
print "held=", held_name(), "\n";
print "end\n";
