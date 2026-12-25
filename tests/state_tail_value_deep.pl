#!/usr/bin/perl
# Deep: `state` as a sub's last statement yields the assigned value, with
# the same persistence and reference identity perl gives it.
#
# Covers the Mojo::IOLoop singleton shape (`sub singleton { state $loop =
# shift->new }` -> `->singleton->reactor`), which perlc used to evaluate to
# undef ("Can't call method on unblessed reference").
#
# NOTE: a `state @arr = (...)` / `state %h = (...)` DECLARATION as the last
# statement in LIST context (returning the whole array) is a separate,
# pre-existing perlc limitation (the same is true of `my @arr = (...)`) and
# is deliberately not exercised here.
use strict;
use warnings;
use feature 'state';

# scalar value persists across calls
sub a { state $x = 42 }
print "a=[", a(), "]\n";
print "a2=[", a(), "]\n";

# string value
sub b { state $s = "hi" }
print "b=[", b(), "]\n";

# `my` last-statement regression
sub c { my $m = 7 }
print "c=[", c(), "]\n";

# state initialised once, then mutated by a later statement; the returned
# value is the LAST statement's, and the state persists between calls
sub d { state $n = 5; $n++ }
print "d=[", d(), "]\n";
print "d2=[", d(), "]\n";

# state with no initializer is undef
sub e { state $z; }
print "e=[", (defined e() ? e() : "undef"), "]\n";

# blessed object: singleton identity (the Mojo::IOLoop shape). The read-back
# clone shares the underlying pval, so `==` stays true and the object stays
# blessed.
package Obj;
sub new { my $cl = shift; bless { id => 9 }, $cl }
package main;
sub singleton { state $loop = "Obj"->new }
my $o1 = singleton();
my $o2 = singleton();
print "ref=[", ref($o1), "] same=", ($o1 == $o2 ? "yes" : "no"),
      " id=", $o1->{id}, "\n";

# an eval block ending in a `state` decl is worth its value
my $r = eval { state $ev = 123 };
print "eval=[", (defined $r ? $r : "undef"), "]\n";

# two different subs' state of the same name are independent
sub g { state $q = 1 }
sub h { state $q = 2 }
print "indep=[", g(), "][", h(), "]\n";

print "done\n";